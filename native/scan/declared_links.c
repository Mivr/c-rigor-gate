#include "unit_structure.h"

#include "buffer.h"
#include "declarations.h"
#include "sites.h"

#include <string.h>

struct link_visit {
    const struct node *node;
    enum name_scope scope;
};

static bool is_linked(const struct declared_child *child)
{
    const struct node *node = child->node;
    const struct point *place = &node->location.expansion;
    bool placed = node->location.present && place->file != NULL && place->line != NO_LINE && !place->file->system && !place->file->gate;
    bool named = node->name.length > 0 && !node_is(node, NODE_IMPLICIT) && (node->kind == KIND_FUNCTION || node->kind == KIND_VARIABLE);
    return placed && named && strcmp(declared_linkage(child), "external") == 0;
}

static struct text plain_bool(struct arena *arena, struct text type)
{
    struct buffer plain;
    buffer_start(&plain, arena);
    for (size_t start = 0, end = 0; start < type.length; start = end + 1) {
        end = start;
        while (end < type.length && type.bytes[end] != ' ') {
            end++;
        }
        struct text token = {type.bytes + start, end - start};
        buffer_add_text(&plain, text_is(token, "bool") ? text_of("_Bool") : token);
        buffer_add_string(&plain, end < type.length ? " " : "");
    }
    return buffer_text(&plain);
}

static struct text canonical_type(struct unit_scan *scan, const struct node *node)
{
    struct type_tokens tokens = c_type_tokens(&scan->types, node_type(node));
    struct arena *arena = scan->work.arena;
    return tokens.known ? plain_bool(arena, tokens_joined(&scan->types.vocabulary, arena, &tokens)) : text_of("");
}

static void add_link(struct unit_scan *scan, struct fact_rows *facts, const struct node *node)
{
    struct arena *arena = facts->arena;
    struct text type = canonical_type(scan, node);
    struct site site = site_of_point(scan->files, &node->location.expansion);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    json_put_literal(arena, fact, "name", json_string(arena, node->name));
    json_put_literal(arena, fact, "kind", json_literal(arena, node->kind == KIND_FUNCTION ? "function" : "object"));
    json_put_literal(arena, fact, "defined", json_boolean(arena, declared_definition(node)));
    json_put_literal(arena, fact, "type", type.length > 0 ? json_string(arena, type) : json_new(arena, JSON_NULL));
    site_key(&key, arena, &site);
    row_key_text(&key, node->name);
    row_key_order_ends(&key);
    row_key_text(&key, type);
    fact_rows_add(facts, &key, fact);
}

static void push(struct arena *arena, struct list *stack, struct link_visit visit)
{
    struct link_visit *slot = list_add(arena, stack, sizeof *slot);
    *slot = visit;
}

struct json_value *declared_links(struct unit_scan *scan)
{
    struct fact_rows facts = {scan->work.arena, {NULL, 0, 0}};
    struct list stack = {NULL, 0, 0};
    push(facts.arena, &stack, (struct link_visit){scan->ast.root, SCOPE_FILE});
    while (stack.count > 0) {
        const struct link_visit *visits = stack.items;
        struct link_visit visit = visits[--stack.count];
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            const struct node *node = visit.node->inner[i];
            struct declared_child child = {node, node == NULL ? SCOPE_BLOCK : declared_scope(visit.node, node, visit.scope)};
            if (node == NULL) {
                continue;
            }
            push(facts.arena, &stack, (struct link_visit){node, child.scope});
            if (is_linked(&child)) {
                add_link(scan, &facts, node);
            }
        }
    }
    return fact_rows_unique_json(&facts);
}
