#include "hidden.h"

#include "node_kinds.h"
#include "code_text.h"
#include "name_table.h"

static const char built_in[] = "<built-in>";
static const char scratch_space[] = "<scratch space>";
static const char unknown_macro[] = "?";

static struct span use_of(const struct generator *generator, const struct ast_origin *origin)
{
    bool here = origin->expanded.has_offset && text_equal(origin->expanded.file, generator->main);
    return (struct span){here, origin->expanded.offset, origin->expanded.offset + origin->expanded.length};
}

static bool is_argument(const struct generator *generator, const struct ast_origin *origin)
{
    bool spelled_here = origin->spelled.has_offset && text_equal(origin->spelled.file, generator->main);
    return spelled_here && use_of(generator, origin).known && origin->spelled.offset > origin->expanded.offset;
}

static struct text macro_at(const struct generator *generator, struct span use)
{
    return use.known ? source_identifier(&generator->source, use.begin) : text_of("");
}

static struct text key_of(struct arena *arena, const struct hidden_code *hidden, struct span use)
{
    struct buffer key;
    buffer_start(&key, arena);
    buffer_add_unsigned(&key, hidden->function.length);
    buffer_add_byte(&key, ' ');
    buffer_add_text(&key, hidden->function);
    buffer_add_unsigned(&key, hidden->macro.length);
    buffer_add_byte(&key, ' ');
    buffer_add_text(&key, hidden->macro);
    if (use.known) {
        buffer_add_unsigned(&key, use.begin);
    } else {
        buffer_add_byte(&key, ' ');
        buffer_add_text(&key, hidden->defined_in);
    }
    return buffer_text(&key);
}

static void record(struct generator *generator, struct pasted_token token, struct text defined_in)
{
    struct hidden_code hidden = {token.function, token.macro, 0, defined_in};
    if (hidden.macro.length == 0) {
        hidden.macro = text_of(unknown_macro);
    }
    struct arena *arena = generator->work.arena;
    if (name_table_add(arena, generator->hidden_seen, key_of(arena, &hidden, token.use))) {
        hidden.line = token.use.known ? source_line_at(&generator->source, token.use.begin) : 0;
        struct hidden_code *kept = list_add(arena, &generator->hidden, sizeof *kept);
        *kept = hidden;
    }
}

static void note_origin(struct generator *generator, struct text function, const struct ast_origin *origin)
{
    struct pasted_token token = {function, {"", 0}, use_of(generator, origin)};
    token.macro = macro_at(generator, token.use);
    if (roots_hold(generator->system_roots, origin->spelled.file)) {
        name_table_add(generator->work.arena, generator->known_system, token.macro);
    } else if (text_is(origin->spelled.file, scratch_space)) {
        struct pasted_token *kept = list_add(generator->work.arena, &generator->pasted, sizeof *kept);
        *kept = token;
    } else if (!text_is(origin->spelled.file, built_in) && !is_argument(generator, origin)) {
        record(generator, token, origin->spelled.file);
    }
}

void hidden_note(struct generator *generator, struct text function, struct ast_node *node)
{
    if (node->origin_count == 0 || ast_is_inert(node) || ast_is_operator(node) || ast_is_attribute(node)) {
        return;
    }
    if (ast_is_constant(generator->work, node)) {
        return;
    }
    bool returns = ast_is(node, "ReturnStmt");
    for (size_t i = 0; i < node->origin_count; i++) {
        if (!returns || node->origins[i].part != ORIGIN_END) {
            note_origin(generator, function, &node->origins[i]);
        }
    }
}

void hidden_finish(struct generator *generator)
{
    const struct pasted_token *pasted = generator->pasted.items;
    for (size_t i = 0; i < generator->pasted.count; i++) {
        if (pasted[i].macro.length == 0 || json_get(generator->known_system, pasted[i].macro) == NULL) {
            record(generator, pasted[i], text_of(scratch_space));
        }
    }
}

static const struct ast_origin *operand_origin(const struct generator *generator, const struct ast_node *node)
{
    for (size_t child = 0; child < node->child_count; child++) {
        for (size_t i = 0; i < node->children[child].origin_count; i++) {
            const struct ast_origin *origin = &node->children[child].origins[i];
            bool product = use_of(generator, origin).known && !roots_hold(generator->system_roots, origin->spelled.file);
            if (product && !is_argument(generator, origin)) {
                return origin;
            }
        }
    }
    return NULL;
}

static bool is_system_operator(const struct generator *generator, const struct ast_node *node)
{
    for (size_t i = 0; i < node->origin_count; i++) {
        struct text file = node->origins[i].spelled.file;
        if (text_is(file, built_in) || roots_hold(generator->system_roots, file)) {
            return true;
        }
    }
    return false;
}

static struct text missing_operator(struct arena *arena, const char *opcode)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "<operator ");
    buffer_add_string(&message, opcode);
    buffer_add_string(&message, " not found between its operands>");
    return buffer_text(&message);
}

void hidden_note_operator(struct generator *generator, struct text function, const struct ast_node *node, struct sought_operator sought)
{
    if (is_system_operator(generator, node)) {
        return;
    }
    const struct ast_origin *origin = operand_origin(generator, node);
    struct pasted_token token = {.function = function};
    if (origin != NULL) {
        token.use = use_of(generator, origin);
        token.macro = macro_at(generator, token.use);
    }
    if (token.macro.length == 0 && sought.left.known) {
        token.use.begin = source_skip_blank(&generator->source, sought.left.end, generator->source.data.length);
        token.use.known = true;
        token.macro = macro_at(generator, token.use);
    }
    token.use.known = token.macro.length > 0;
    bool named = origin != NULL && origin->spelled.file.length > 0;
    record(generator, token, named ? origin->spelled.file : missing_operator(generator->work.arena, sought.opcode));
}

static bool is_toolchain_only(const struct generator *generator, const struct ast_node *node)
{
    for (size_t i = 0; i < node->origin_count; i++) {
        const struct ast_origin *origin = &node->origins[i];
        bool known = text_is(origin->spelled.file, built_in) || roots_hold(generator->system_roots, origin->spelled.file);
        if (!known && !is_argument(generator, origin)) {
            return false;
        }
    }
    for (size_t i = 0; i < node->child_count; i++) {
        if (!is_toolchain_only(generator, &node->children[i])) {
            return false;
        }
    }
    return true;
}

struct span hidden_value_span(const struct generator *generator, const struct ast_node *node)
{
    if (node == NULL) {
        return (struct span){.known = false};
    }
    if (node->span.known) {
        return node->span;
    }
    struct span shown = node->shown;
    shown.known = shown.known && is_toolchain_only(generator, node) &&
                  code_is_balanced(generator->work.arena, source_slice(&generator->source, shown));
    return shown;
}
