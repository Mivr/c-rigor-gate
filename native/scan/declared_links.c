#include "unit_structure.h"

#include "buffer.h"
#include "declarations.h"
#include "linked_types.h"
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

static struct text canonical_type(struct linked_types *types, const struct node *node)
{
    return linked_type_text(types, node_type(node));
}

struct link_walk {
    struct unit_scan *scan;
    struct linked_types types;
    struct fact_rows facts;
    struct list stack;
};

static bool defines(const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        const struct node *child = node->inner[i];
        if (child != NULL && child->kind == KIND_ALIAS_ATTRIBUTE && node_is(child, NODE_HAS_ALIAS)) {
            return true;
        }
    }
    return declared_definition(node);
}

static void add_link(struct link_walk *walk, const struct node *node)
{
    struct arena *arena = walk->facts.arena;
    struct text type = canonical_type(&walk->types, node);
    struct site site = site_of_point(walk->scan->files, &node->location.expansion);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    json_put_literal(arena, fact, "name", json_string(arena, node->name));
    json_put_literal(arena, fact, "kind", json_literal(arena, node->kind == KIND_FUNCTION ? "function" : "object"));
    json_put_literal(arena, fact, "defined", json_boolean(arena, defines(node)));
    json_put_literal(arena, fact, "type", type.length > 0 ? json_string(arena, type) : json_new(arena, JSON_NULL));
    site_key(&key, arena, &site);
    row_key_text(&key, node->name);
    row_key_order_ends(&key);
    row_key_text(&key, type);
    fact_rows_add(&walk->facts, &key, fact);
}

static void push(struct link_walk *walk, struct link_visit visit)
{
    struct link_visit *slot = list_add(walk->facts.arena, &walk->stack, sizeof *slot);
    *slot = visit;
}

static void visit_child(struct link_walk *walk, struct link_visit visit, const struct node *node)
{
    if (node == NULL) {
        return;
    }
    struct declared_child child = {node, declared_scope(visit.node, node, visit.scope)};
    push(walk, (struct link_visit){node, child.scope});
    if (is_linked(&child)) {
        add_link(walk, node);
    }
}

struct json_value *declared_links(struct unit_scan *scan)
{
    struct link_walk *walk = arena_allocate(scan->work.arena, sizeof *walk);
    memset(walk, 0, sizeof *walk);
    walk->scan = scan;
    walk->facts.arena = scan->work.arena;
    linked_types_open(&walk->types, scan->work.arena, scan->ast.root);
    push(walk, (struct link_visit){scan->ast.root, SCOPE_FILE});
    while (walk->stack.count > 0) {
        const struct link_visit *visits = walk->stack.items;
        struct link_visit visit = visits[--walk->stack.count];
        for (size_t i = 0; i < visit.node->inner_count; i++) {
            visit_child(walk, visit, visit.node->inner[i]);
        }
    }
    return fact_rows_unique_json(&walk->facts);
}
