#include "catalog_casts.h"

#include "pytext.h"
#include "sites.h"

static const char catalog_record[] = "struct ev_catalog";
static const char entry_record[] = "struct ev_entry";

static bool holds(struct unit_scan *scan, struct text type, const char *record)
{
    return type.length > 0 && c_type_holds_record(&scan->types, type, text_of(record));
}

static struct text pointee(struct arena *arena, struct text type)
{
    struct text none = {NULL, 0};
    size_t star = type.length;
    if (text_contains(type, "(*)")) {
        return text_replace_all(arena, type, text_of("(*)"), text_of(""));
    }
    while (star > 0 && type.bytes[star - 1] != '*') {
        star--;
    }
    return star == 0 ? none : text_slice(type, 0, star - 1);
}

static bool is_product_node(const struct node *node)
{
    const struct spot *spot = node->begin.present ? &node->begin : &node->location;
    const struct point *place = &spot->expansion;
    return spot->present && place->file != NULL && place->line != NO_LINE && !place->file->system && !place->file->gate;
}

static void add_use(struct catalog_uses *uses, const struct node *node, const char *kind, struct text type)
{
    struct arena *arena = uses->rows.arena;
    if (!is_product_node(node)) {
        return;
    }
    struct site site = site_of(uses->scan->files, node);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    json_put_literal(arena, fact, "kind", json_literal(arena, kind));
    json_put_literal(arena, fact, "type", json_string(arena, type));
    site_key(&key, arena, &site);
    row_key_text(&key, text_of(kind));
    row_key_text(&key, type);
    row_key_order_ends(&key);
    fact_rows_add(&uses->rows, &key, fact);
}

static bool points_to_built(struct unit_scan *scan, struct text type)
{
    struct text target = pointee(scan->work.arena, type);
    return holds(scan, target, catalog_record) || holds(scan, target, entry_record);
}

static void note_cast(struct catalog_uses *uses, const struct node *node)
{
    bool casting = node->kind == KIND_EXPLICIT_CAST || node->kind == KIND_IMPLICIT_CAST;
    bool converts = node->cast == CAST_BITS || node->cast == CAST_INTEGER_TO_POINTER;
    if (!casting || !converts) {
        return;
    }
    if (points_to_built(uses->scan, node->type) || points_to_built(uses->scan, node->desugared_type)) {
        add_use(uses, node, "cast", node->type);
    }
}

static void note_size(struct catalog_uses *uses, const struct node *node)
{
    const struct node *child = node_first_child(node);
    bool argument = node->argument_type.length > 0;
    if (node->kind != KIND_TYPE_TRAIT || (!argument && child == NULL)) {
        return;
    }
    struct text measured = argument ? node->argument_type : child->type;
    struct text plain = argument ? node->argument_desugared : child->desugared_type;
    if (holds(uses->scan, measured, catalog_record) || holds(uses->scan, plain, catalog_record)) {
        add_use(uses, node, "size", measured);
    }
}

void catalog_uses_note(struct catalog_uses *uses, const struct node *node, bool in_catalog)
{
    note_cast(uses, node);
    if (!in_catalog) {
        note_size(uses, node);
    }
}
