#include "c_types.h"

#include "pytext.h"
#include "type_expand.h"

#include <string.h>

static struct type_tokens read_tokens(struct c_types *types, struct text type)
{
    struct arena scratch;
    arena_open(&scratch);
    const struct typedef_rules rules = {types->work, &types->vocabulary, &types->typedefs};
    struct type_tokens tokens = type_expand(&rules, &scratch, type);
    if (tokens.known) {
        tokens = type_unify(&types->vocabulary, &scratch, &tokens);
        tokens = tokens_join(types->work.arena, &tokens, 1);
    }
    arena_close(&scratch);
    return tokens;
}

static struct type_facts *facts_of(struct c_types *types, unsigned name)
{
    if (id_map_add(types->work.arena, &types->fact_index, name, (unsigned)types->facts.count)) {
        struct type_facts *fresh = arena_allocate(types->work.arena, sizeof *fresh);
        struct type_facts **slot = list_add(types->work.arena, &types->facts, sizeof *slot);
        memset(fresh, 0, sizeof *fresh);
        *slot = fresh;
        fresh->tokens = read_tokens(types, names_spelling(types->names, name));
    }
    struct type_facts *const *items = types->facts.items;
    return items[*id_map_value(&types->fact_index, name)];
}

struct type_tokens c_type_tokens(struct c_types *types, struct text type)
{
    return facts_of(types, names_add(types->names, type))->tokens;
}

static bool is_balanced(const struct type_vocabulary *vocabulary, const struct type_tokens *tokens)
{
    size_t depth = 0;
    for (size_t i = 0; i < tokens->count; i++) {
        depth += is_mark(vocabulary, tokens->items[i], MARK_OPEN_PARENTHESIS) ? 1 : 0;
        depth -= is_mark(vocabulary, tokens->items[i], MARK_CLOSE_PARENTHESIS) ? 1 : 0;
        if (depth == 0) {
            return i + 1 == tokens->count;
        }
    }
    return false;
}

static bool holds_pointer(const struct type_vocabulary *vocabulary, const struct type_tokens *tokens, size_t open)
{
    static const enum type_mark marks[] = {MARK_OPEN_PARENTHESIS, MARK_STAR, MARK_CLOSE_PARENTHESIS, MARK_OPEN_PARENTHESIS};
    for (size_t i = 0; i < sizeof marks / sizeof marks[0]; i++) {
        if (open + i >= tokens->count || !is_mark(vocabulary, tokens->items[open + i], marks[i])) {
            return false;
        }
    }
    return true;
}

static size_t function_start(const struct type_vocabulary *vocabulary, const struct type_tokens *tokens, bool pointer)
{
    size_t open = find_mark(vocabulary, tokens, MARK_OPEN_PARENTHESIS);
    bool starred = open + 1 < tokens->count && is_mark(vocabulary, tokens->items[open + 1], MARK_STAR);
    bool readable = open > 0 && open < tokens->count && find_mark(vocabulary, tokens, MARK_OPEN_BRACKET) == tokens->count &&
                    find_mark(vocabulary, tokens, MARK_UNNAMED) == tokens->count;
    bool wanted = pointer ? holds_pointer(vocabulary, tokens, open) : !starred;
    return readable && wanted ? open : 0;
}

static unsigned read_function(struct c_types *types, const struct type_tokens *tokens, bool pointer)
{
    enum { POINTER_TOKENS = 3 };
    const struct type_vocabulary *vocabulary = &types->vocabulary;
    size_t open = tokens->known ? function_start(vocabulary, tokens, pointer) : 0;
    if (open == 0) {
        return NAME_NONE;
    }
    struct type_tokens parts[] = {tokens_part(tokens, 0, open), tokens_part(tokens, pointer ? open + POINTER_TOKENS : open, tokens->count)};
    if (!is_balanced(vocabulary, &parts[1])) {
        return NAME_NONE;
    }
    struct type_tokens whole = tokens_join(types->work.arena, parts, 2);
    return names_add(types->names, tokens_joined(vocabulary, types->work.arena, &whole));
}

static unsigned function_of(struct c_types *types, unsigned name, bool pointer)
{
    struct type_facts *facts = facts_of(types, name);
    if (pointer && !facts->has_function_pointer) {
        facts->function_pointer = read_function(types, &facts->tokens, true);
        facts->has_function_pointer = true;
    }
    if (!pointer && !facts->has_function) {
        facts->function = read_function(types, &facts->tokens, false);
        facts->has_function = true;
    }
    return pointer ? facts->function_pointer : facts->function;
}

struct json_value *c_type_function(struct c_types *types, struct text type, bool pointer)
{
    unsigned function = function_of(types, names_add(types->names, type), pointer);
    return function == NAME_NONE ? json_new(types->work.arena, JSON_NULL)
                                 : json_string(types->work.arena, names_spelling(types->names, function));
}

static bool is_array_token(const struct type_vocabulary *vocabulary, unsigned token)
{
    return is_mark(vocabulary, token, MARK_OPEN_BRACKET) || is_mark(vocabulary, token, MARK_CLOSE_BRACKET) ||
           is_number_token(vocabulary, token);
}

static void read_function_shape(struct c_types *types, struct type_facts *facts, size_t open)
{
    const struct type_vocabulary *vocabulary = &types->vocabulary;
    const struct type_tokens *tokens = &facts->tokens;
    size_t end = open + 1;
    facts->shape = SHAPE_UNKNOWN;
    while (end < tokens->count &&
           (is_mark(vocabulary, tokens->items[end], MARK_STAR) || is_array_token(vocabulary, tokens->items[end]))) {
        end++;
    }
    bool pointer = end > open + 1 && end < tokens->count && is_mark(vocabulary, tokens->items[end], MARK_CLOSE_PARENTHESIS) &&
                   is_mark(vocabulary, tokens->items[open + 1], MARK_STAR);
    if (!pointer) {
        return;
    }
    struct type_tokens parts[] = {tokens_part(tokens, 0, open + 2), tokens_part(tokens, end, tokens->count)};
    struct type_tokens whole = tokens_join(types->work.arena, parts, 2);
    unsigned name = names_add(types->names, tokens_joined(vocabulary, types->work.arena, &whole));
    facts->shape_name = function_of(types, name, true);
    facts->shape = facts->shape_name == NAME_NONE ? SHAPE_UNKNOWN : SHAPE_FUNCTION;
}

static void read_object_shape(struct c_types *types, struct type_facts *facts)
{
    const struct type_vocabulary *vocabulary = &types->vocabulary;
    struct type_tokens tokens = facts->tokens;
    facts->shape = SHAPE_PLAIN;
    while (tokens.count > 0 && is_array_token(vocabulary, tokens.items[tokens.count - 1])) {
        tokens.count--;
    }
    bool record = tokens.count > 0 && (tokens.items[0] == vocabulary->words[WORD_STRUCT] ||
                                       tokens.items[0] == vocabulary->words[WORD_UNION]);
    if (!record || find_mark(vocabulary, &tokens, MARK_STAR) < tokens.count) {
        return;
    }
    tokens.count = tokens.count > 2 ? 2 : tokens.count;
    struct text name = tokens_joined(vocabulary, types->work.arena, &tokens);
    facts->shape = text_ends_with(name, text_of("__anon__")) ? SHAPE_UNNAMED_RECORD : SHAPE_RECORD;
    facts->shape_name = names_add(types->names, name);
}

const struct type_facts *c_type_shape(struct c_types *types, unsigned name)
{
    struct type_facts *facts = facts_of(types, name);
    if (facts->shape != SHAPE_UNREAD) {
        return facts;
    }
    size_t open = find_mark(&types->vocabulary, &facts->tokens, MARK_OPEN_PARENTHESIS);
    if (!facts->tokens.known) {
        facts->shape = SHAPE_UNKNOWN;
    } else if (open < facts->tokens.count) {
        read_function_shape(types, facts, open);
    } else {
        read_object_shape(types, facts);
    }
    return facts;
}
