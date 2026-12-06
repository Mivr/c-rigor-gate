#include "defined_catalogs.h"

#include "sites.h"

struct owned {
    const struct node *node;
    const struct node *owner;
    bool in_catalog;
};

struct catalog_walk {
    struct unit_scan *scan;
    struct fact_rows rows;
    struct catalog_uses uses;
    struct list stack;
};

static const char catalog_record[] = "struct ev_catalog";

static bool holds_catalog(struct unit_scan *scan, const struct node *node)
{
    struct text record = text_of(catalog_record);
    return c_type_holds_record(&scan->types, node->type, record) || c_type_holds_record(&scan->types, node->desugared_type, record);
}

static bool is_definition(const struct node *node)
{
    bool defined = node_is(node, NODE_HAS_INITIALIZER) || !node_is(node, NODE_EXTERN);
    return node->kind == KIND_VARIABLE && !node_is(node, NODE_IMPLICIT) && defined;
}

static bool is_product_place(const struct node *node)
{
    const struct point *place = &node->location.expansion;
    bool placed = node->location.present && place->file != NULL && place->line != NO_LINE;
    return placed && !place->file->system && !place->file->gate;
}

static void add_owner(struct catalog_walk *walk, const struct node *owner)
{
    struct arena *arena = walk->rows.arena;
    if (owner == NULL || !is_product_place(owner)) {
        return;
    }
    struct site site = site_of_point(walk->scan->files, &owner->location.expansion);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    json_put_literal(arena, fact, "object", json_string(arena, owner->name));
    site_key(&key, arena, &site);
    row_key_text(&key, owner->name);
    row_key_order_ends(&key);
    fact_rows_add(&walk->rows, &key, fact);
}

static void push(struct catalog_walk *walk, const struct node *node, struct owned parent)
{
    struct owned *slot = list_add(walk->rows.arena, &walk->stack, sizeof *slot);
    *slot = parent;
    slot->node = node;
}

static void visit(struct catalog_walk *walk, struct owned seen)
{
    const struct node *node = seen.node;
    bool defined = is_definition(node);
    bool held = (defined || node->kind == KIND_INIT_LIST) && holds_catalog(walk->scan, node);
    struct owned inner = seen;
    if (defined || node->kind == KIND_FUNCTION) {
        inner.owner = node;
        inner.in_catalog = defined && held;
    }
    if (held) {
        add_owner(walk, inner.owner);
    }
    catalog_uses_note(&walk->uses, node, inner.in_catalog);
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node->inner[i] != NULL) {
            push(walk, node->inner[i], inner);
        }
    }
}

struct catalog_facts defined_catalogs(struct unit_scan *scan)
{
    struct arena *arena = scan->work.arena;
    struct catalog_walk walk = {scan, {arena, {NULL, 0, 0}}, {scan, {arena, {NULL, 0, 0}}}, {NULL, 0, 0}};
    struct owned root = {scan->ast.root, NULL, false};
    struct catalog_facts facts;
    push(&walk, scan->ast.root, root);
    while (walk.stack.count > 0) {
        const struct owned *items = walk.stack.items;
        visit(&walk, items[--walk.stack.count]);
    }
    facts.catalogs = fact_rows_unique_json(&walk.rows);
    facts.casts = fact_rows_unique_json(&walk.uses.rows);
    return facts;
}
