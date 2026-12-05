#include "toolchain_code.h"

struct code_body {
    struct id_map names;
    struct id_map watched;
    struct list callees;
};

static void report_pending(struct toolchain_code *code)
{
    const struct fact *pending = code->pending.items;
    for (size_t i = 0; i < code->pending.count; i++) {
        fact_add(code->names->arena, &code->direct, pending[i].name, pending[i].place);
    }
}

static void lose(struct toolchain_code *code)
{
    code->lost = true;
    report_pending(code);
}

static struct code_body *find_body(const struct toolchain_code *code, unsigned name)
{
    const unsigned *index = id_map_value(&code->body_index, name);
    struct code_body *bodies = code->bodies.items;
    return index == NULL ? NULL : &bodies[*index];
}

static void add_to_bodies(struct toolchain_code *code, const struct list *owners, const struct id_map *values)
{
    const unsigned *names = owners->items;
    struct arena *arena = code->names->arena;
    for (size_t i = 0; i < owners->count; i++) {
        if (id_map_add(arena, &code->body_index, names[i], (unsigned)code->bodies.count)) {
            list_add(arena, &code->bodies, sizeof(struct code_body));
        }
        id_map_add_all(arena, &find_body(code, names[i])->names, values);
    }
}

static void read_initialiser(struct toolchain_code *code)
{
    struct name_span head = span_of(&code->head);
    size_t equals = top_equals(head);
    if (equals == head.count) {
        return;
    }
    struct id_map values = {{NULL, 0, 0}, NULL, 0};
    for (size_t i = equals; i < head.count; i++) {
        if (names_is(code->names, head.names[i], NAME_IDENTIFIER)) {
            id_map_add(code->names->arena, &values, head.names[i], 0);
        }
    }
    struct list owners = declared_in(code->names, span_part(head, 0, equals));
    add_to_bodies(code, &owners, &values);
}

static bool is_assembly(struct name_span head)
{
    size_t start = 0;
    while (start < head.count && head.names[start] == NAME_EXTENSION_MARK) {
        start++;
    }
    unsigned first = start < head.count ? head.names[start] : NAME_NONE;
    return first == NAME_ASM || first == NAME_ASM_PREFIX || first == NAME_ASM_BOTH;
}

static void clear_declaration(struct toolchain_code *code)
{
    code->head.count = 0;
    code->pending.count = 0;
}

static void end_declaration(struct toolchain_code *code)
{
    read_initialiser(code);
    if (is_assembly(span_of(&code->head))) {
        report_pending(code);
    }
    clear_declaration(code);
}

static void open_body(struct toolchain_code *code)
{
    struct id_map empty = {{NULL, 0, 0}, NULL, 0};
    code->opened = owner_of(code->names, span_of(&code->head));
    if (code->opened.kind == OWNER_UNKNOWN) {
        lose(code);
        return;
    }
    code->depth = 1;
    code->body = empty;
}

static void read_file_scope(struct toolchain_code *code, unsigned name)
{
    if (name == NAME_OPEN_BRACE) {
        open_body(code);
    } else if (name == NAME_CLOSE_BRACE) {
        lose(code);
    } else if (name == NAME_SEMICOLON) {
        end_declaration(code);
    } else {
        head_add(code->names, &code->head, name);
    }
}

static void read_body(struct toolchain_code *code, struct token token)
{
    if (token.kind == TOKEN_IDENTIFIER) {
        id_map_add(code->names->arena, &code->body, token.name, 0);
    }
    code->depth += (token.name == NAME_OPEN_BRACE) - (token.name == NAME_CLOSE_BRACE);
    if (code->depth > 0) {
        return;
    }
    add_to_bodies(code, &code->opened.names, &code->body);
    if (code->opened.kind == OWNER_FUNCTION) {
        clear_declaration(code);
    } else {
        head_add(code->names, &code->head, NAME_BOTH_BRACES);
    }
}

void toolchain_code_feed(struct toolchain_code *code, struct token token, struct place place)
{
    if (token.kind == TOKEN_IDENTIFIER && names_is(code->names, token.name, NAME_WATCHED)) {
        struct list *facts = code->lost ? &code->direct : &code->pending;
        fact_add(code->names->arena, facts, names_spelling(code->names, token.name), place);
    }
    if (code->lost) {
        return;
    }
    if (code->depth == 0) {
        read_file_scope(code, token.name);
    } else {
        read_body(code, token);
    }
}

void toolchain_code_leave(struct toolchain_code *code)
{
    if (code->depth > 0 && !code->lost) {
        lose(code);
    }
}

static void list_callees(const struct toolchain_code *code, struct code_body *body)
{
    struct arena *arena = code->names->arena;
    for (size_t i = 0; i < body->names.pairs.count; i++) {
        unsigned name = id_map_key(&body->names, i);
        struct code_body *callee = find_body(code, name);
        if (names_is(code->names, name, NAME_WATCHED)) {
            id_map_add(arena, &body->watched, name, 0);
        }
        if (callee != NULL && callee != body) {
            struct code_body **slot = list_add(arena, &body->callees, sizeof *slot);
            *slot = callee;
        }
    }
}

static bool charge_callees(struct arena *arena, struct code_body *body)
{
    size_t before = body->watched.pairs.count;
    struct code_body *const *callees = body->callees.items;
    for (size_t i = 0; i < body->callees.count; i++) {
        id_map_add_all(arena, &body->watched, &callees[i]->watched);
    }
    return body->watched.pairs.count > before;
}

void toolchain_code_settle(struct toolchain_code *code)
{
    struct code_body *bodies = code->bodies.items;
    for (size_t i = 0; i < code->bodies.count; i++) {
        list_callees(code, &bodies[i]);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < code->bodies.count; i++) {
            changed = charge_callees(code->names->arena, &bodies[i]) || changed;
        }
    }
}

const struct id_map *toolchain_code_reach(const struct toolchain_code *code, unsigned name)
{
    const struct code_body *body = find_body(code, name);
    return body == NULL ? NULL : &body->watched;
}
