#include "catalog.h"

#include <string.h>

struct shape_slot {
    struct catalog_shape shape;
    bool busy;
};

static struct catalog_span type_span(const struct catalog_source *source, size_t start, size_t end)
{
    bool tagged = catalog_token_is(source, start, "struct");
    size_t name = tagged ? start + 1 : start;
    bool single = name + 1 == end && catalog_token_kind_is(source, name, CATALOG_NAME);
    return single ? (struct catalog_span){start, end} : (struct catalog_span){0, 0};
}

static struct shape_slot *cached(struct catalog_scan *scan, size_t unit, struct text type)
{
    struct shape_slot **slots = scan->shapes.items;
    for (size_t i = 0; i < scan->shapes.count; i++) {
        if (slots[i]->shape.unit == unit && text_equal(slots[i]->shape.type, type)) {
            return slots[i];
        }
    }
    return NULL;
}

static const struct catalog_layout *layout_of(struct catalog_scan *scan, size_t unit, struct catalog_span type)
{
    const struct catalog_source *source = &scan->units[unit].source;
    bool tagged = catalog_token_is(source, type.start, "struct");
    struct text name = source->tokens[type.end - 1].text;
    const struct catalog_layout *layout = catalog_layout_named(scan, unit, name);
    if (layout != NULL && layout->is_tag != tagged) {
        catalog_finding(scan, "layout-not-found", text_of(""), name);
        return NULL;
    }
    return layout;
}

struct catalog_shape *catalog_shape_of(struct catalog_scan *scan, size_t unit, struct catalog_span type)
{
    const struct catalog_source *source = &scan->units[unit].source;
    struct text spelled = catalog_span_text(scan->work.arena, source, type);
    struct shape_slot *slot = cached(scan, unit, spelled);
    if (slot != NULL) {
        return slot->busy || !slot->shape.readable ? NULL : &slot->shape;
    }
    slot = arena_allocate(scan->work.arena, sizeof *slot);
    memset(slot, 0, sizeof *slot);
    slot->shape.type = spelled;
    slot->shape.unit = unit;
    slot->busy = true;
    *(struct shape_slot **)list_add(scan->work.arena, &scan->shapes, sizeof slot) = slot;
    const struct catalog_layout *layout = layout_of(scan, unit, type);
    if (layout != NULL) {
        catalog_shape_read(scan, &slot->shape, layout);
    }
    slot->busy = false;
    return slot->shape.readable ? &slot->shape : NULL;
}

static bool read_type(struct catalog_place place, size_t *index, const struct catalog_shape **shape)
{
    const struct catalog_source *source = &place.scan->units[place.unit].source;
    size_t open = *index + 1;
    size_t close = catalog_token_is(source, open, "(") ? catalog_matching(source, open) : 0;
    size_t comma = open + 1;
    while (comma < close && !catalog_token_is(source, comma, ",")) {
        comma++;
    }
    struct catalog_span type = type_span(source, open + 1, comma);
    if (close == 0 || close >= place.span.end || type.end == 0) {
        return false;
    }
    *shape = catalog_shape_of(place.scan, place.unit, type);
    *index = comma;
    return *shape != NULL;
}

bool catalog_sizeof_type(struct catalog_place place, size_t *index, struct catalog_number *number)
{
    const struct catalog_source *source = &place.scan->units[place.unit].source;
    const struct catalog_shape *shape = NULL;
    size_t place_index = *index;
    if (!read_type(place, &place_index, &shape) || !catalog_token_is(source, place_index, ")")) {
        return false;
    }
    *number = (struct catalog_number){false, shape->size};
    *index = place_index + 1;
    return true;
}

static bool is_path(const struct catalog_source *source, struct catalog_span span)
{
    bool good = span.end > span.start && (span.end - span.start) % 2 == 1;
    for (size_t i = span.start; good && i < span.end; i++) {
        good = (i - span.start) % 2 == 0 ? catalog_token_kind_is(source, i, CATALOG_NAME) : catalog_token_is(source, i, ".");
    }
    return good;
}

const struct catalog_leaf *catalog_leaf_named(const struct catalog_shape *shape, struct text path)
{
    const struct catalog_leaf *leaves = shape->leaves.items;
    for (size_t i = 0; i < shape->leaves.count; i++) {
        bool inside = text_starts_with(leaves[i].path, path) && leaves[i].path.length > path.length && leaves[i].path.bytes[path.length] == '.';
        if (text_equal(leaves[i].path, path) || inside) {
            return &leaves[i];
        }
    }
    return NULL;
}

bool catalog_offsetof(struct catalog_place place, size_t *index, struct catalog_number *number)
{
    const struct catalog_source *source = &place.scan->units[place.unit].source;
    const struct catalog_shape *shape = NULL;
    size_t comma = *index;
    if (!read_type(place, &comma, &shape) || !catalog_token_is(source, comma, ",")) {
        return false;
    }
    size_t close = catalog_matching(source, *index + 1);
    struct catalog_span path = {comma + 1, close};
    const struct catalog_leaf *leaf = is_path(source, path) ? catalog_leaf_named(shape, catalog_span_text(place.scan->work.arena, source, path)) : NULL;
    if (leaf == NULL) {
        return false;
    }
    *number = (struct catalog_number){false, leaf->offset};
    *index = close + 1;
    return true;
}
