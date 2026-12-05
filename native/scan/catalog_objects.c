#include "catalog.h"

#include <stdint.h>

struct pattern {
    enum catalog_object_kind kind;
    size_t name;
    size_t open;
    bool is_static;
};

static bool tokens_are(const struct catalog_source *source, size_t index, const char *const *words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (!catalog_token_is(source, index + i, words[i])) {
            return false;
        }
    }
    return true;
}

static bool array_tail(const struct catalog_source *source, size_t index)
{
    static const char *const words[] = {"[", "]", "=", "{"};
    return tokens_are(source, index, words, sizeof words / sizeof words[0]);
}

static bool pointer_pattern(const struct catalog_source *source, size_t type, struct pattern *found)
{
    bool entry = catalog_token_is(source, type, "ev_entry");
    bool shaped = (entry || catalog_token_is(source, type, "ev_catalog")) && catalog_token_is(source, type + 2, "const") &&
                  catalog_token_kind_is(source, type + 3, CATALOG_NAME) && array_tail(source, type + 4);
    found->kind = entry ? OBJECT_ENTRIES : OBJECT_LIBRARIES;
    found->name = type + 3;
    found->open = type + 7;
    return shaped;
}

static bool plain_pattern(const struct catalog_source *source, size_t type, struct pattern *found)
{
    bool fields = catalog_token_is(source, type, "ev_field");
    bool entry = catalog_token_is(source, type, "ev_entry");
    bool named = catalog_token_kind_is(source, type + 1, CATALOG_NAME);
    if (fields) {
        found->kind = OBJECT_FIELDS;
        found->open = type + 5;
        return named && array_tail(source, type + 2);
    }
    found->kind = entry ? OBJECT_ENTRY : OBJECT_CATALOG;
    found->open = type + 3;
    bool assigned = catalog_token_is(source, type + 2, "=") && catalog_token_is(source, type + 3, "{");
    return (entry || catalog_token_is(source, type, "ev_catalog")) && named && assigned;
}

static bool match(const struct catalog_source *source, size_t start, struct pattern *found)
{
    found->is_static = catalog_token_is(source, start, "static");
    size_t type = found->is_static ? start + 2 : start + 1;
    if (!catalog_token_is(source, type - 1, "const")) {
        return false;
    }
    found->name = type + 1;
    bool shaped = catalog_token_is(source, type + 1, "*") ? pointer_pattern(source, type, found) : plain_pattern(source, type, found);
    return shaped && catalog_token_is(source, catalog_matching(source, found->open) + 1, ";");
}

static void add_object(struct catalog_scan *scan, size_t unit, const struct pattern *found)
{
    struct catalog_unit *owner = &scan->units[unit];
    struct catalog_object *object = list_add(scan->work.arena, &owner->objects, sizeof *object);
    size_t close = catalog_matching(&owner->source, found->open);
    *object = (struct catalog_object){found->kind, owner->source.tokens[found->name].text, found->is_static, {found->open + 1, close}, unit, found->name};
}

static void measure_depths(struct catalog_scan *scan, struct catalog_unit *owner)
{
    size_t depth = 0;
    owner->depths = arena_allocate(scan->work.arena, (owner->source.count + 1) * sizeof *owner->depths);
    for (size_t i = 0; i < owner->source.count; i++) {
        const struct text spelling = owner->source.tokens[i].text;
        bool closes = text_is(spelling, "}") || text_is(spelling, ")") || text_is(spelling, "]");
        depth = closes && depth > 0 ? depth - 1 : depth;
        owner->depths[i] = depth;
        depth += text_is(spelling, "{") || text_is(spelling, "(") || text_is(spelling, "[") ? 1 : 0;
    }
}

void catalog_objects_find(struct catalog_scan *scan, size_t unit)
{
    struct catalog_unit *owner = &scan->units[unit];
    struct pattern found;
    measure_depths(scan, owner);
    for (size_t i = 0; i < owner->source.count; i++) {
        bool start = i == 0 || catalog_token_is(&owner->source, i - 1, ";") || catalog_token_is(&owner->source, i - 1, "}");
        if (start && owner->depths[i] == 0 && match(&owner->source, i, &found)) {
            add_object(scan, unit, &found);
        }
    }
}

static size_t count_named(const struct catalog_unit *owner, struct text name, const struct catalog_object **last)
{
    const struct catalog_object *objects = owner->objects.items;
    size_t count = 0;
    for (size_t i = 0; i < owner->objects.count; i++) {
        if (text_equal(objects[i].name, name)) {
            count++;
            *last = &objects[i];
        }
    }
    return count;
}

static const struct catalog_object *find_outside(struct catalog_scan *scan, size_t unit, struct text name, enum catalog_object_kind kind)
{
    const struct catalog_object *found = NULL;
    size_t outside = 0;
    for (size_t other = 0; other < scan->unit_count; other++) {
        const struct catalog_object *candidate = NULL;
        size_t named = other == unit ? 0 : count_named(&scan->units[other], name, &candidate);
        bool visible = named == 1 && !candidate->is_static && candidate->kind == kind;
        outside += visible ? 1 : named;
        found = visible ? candidate : found;
    }
    return outside == 1 ? found : NULL;
}

const struct catalog_object *catalog_object_find(struct catalog_scan *scan, size_t unit, struct text name, enum catalog_object_kind kind)
{
    const struct catalog_object *found = NULL;
    size_t local = count_named(&scan->units[unit], name, &found);
    if (local > 0) {
        return local == 1 && found->kind == kind ? found : NULL;
    }
    return find_outside(scan, unit, name, kind);
}

static bool is_declaration(const struct catalog_unit *owner, size_t index, enum catalog_object_kind kind)
{
    const struct catalog_source *source = &owner->source;
    bool single = kind == OBJECT_ENTRY || kind == OBJECT_CATALOG;
    return single && index >= 3 && catalog_token_is(source, index - 3, "extern") && catalog_token_is(source, index - 2, "const") &&
           catalog_token_is(source, index - 1, catalog_type_word(kind)) && catalog_token_is(source, index + 1, ";");
}

static bool is_definition(const struct catalog_unit *owner, size_t index)
{
    const struct catalog_object *objects = owner->objects.items;
    for (size_t i = 0; i < owner->objects.count; i++) {
        if (objects[i].place == index) {
            return true;
        }
    }
    return false;
}

static bool well_formed(const struct catalog_unit *owner, struct text name, enum catalog_object_kind kind)
{
    for (size_t i = 0; i < owner->source.count; i++) {
        bool same = owner->depths[i] == 0 && text_equal(owner->source.tokens[i].text, name);
        if (same && !is_definition(owner, i) && !is_declaration(owner, i, kind)) {
            return false;
        }
    }
    return true;
}

static bool refuse(struct catalog_place place, const char *rule, enum catalog_object_kind kind)
{
    const struct catalog_source *source = &place.scan->units[place.unit].source;
    catalog_finding(place.scan, rule, text_of(catalog_type_word(kind)), catalog_span_text(place.scan->work.arena, source, place.span));
    return false;
}

static bool is_reference(const struct catalog_source *source, struct catalog_span span, bool address)
{
    size_t name = address ? span.start + 1 : span.start;
    bool marked = !address || catalog_token_is(source, span.start, "&");
    return span.end == name + 1 && marked && catalog_token_kind_is(source, name, CATALOG_NAME);
}

bool catalog_reference(struct catalog_place place, enum catalog_object_kind kind, const struct catalog_object **found)
{
    struct catalog_scan *scan = place.scan;
    const struct catalog_source *source = &scan->units[place.unit].source;
    bool address = kind == OBJECT_ENTRY || kind == OBJECT_CATALOG;
    size_t name = address ? place.span.start + 1 : place.span.start;
    if (!is_reference(source, place.span, address)) {
        return refuse(place, "value-form", kind);
    }
    *found = catalog_object_find(scan, place.unit, source->tokens[name].text, kind);
    if (*found == NULL || (!address && (*found)->unit != place.unit)) {
        return refuse(place, "symbol-not-found", kind);
    }
    bool formed = well_formed(&scan->units[place.unit], (*found)->name, kind) && well_formed(&scan->units[(*found)->unit], (*found)->name, kind);
    return formed || refuse(place, "symbol-form", kind);
}
