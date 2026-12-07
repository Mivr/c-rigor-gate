#include "wiring.h"

struct wiring_match {
    enum wiring_kind kind;
    size_t name;
    size_t open;
    bool is_static;
};

static const enum wiring_kind single_kinds[] = {WIRING_APPLICATION, WIRING_SYSTEM, WIRING_MODULE};
static const enum wiring_kind array_kinds[] = {WIRING_SUBSYSTEMS, WIRING_INSTANCES, WIRING_BINDS,     WIRING_KIND_REFS, WIRING_ROUTES,
                                               WIRING_HANDLERS,   WIRING_EMITS,     WIRING_FOLDS,     WIRING_SELECTORS, WIRING_READS};

static bool kind_of(const struct catalog_source *source, size_t type, bool array, enum wiring_kind *kind)
{
    const enum wiring_kind *kinds = array ? array_kinds : single_kinds;
    size_t count = array ? sizeof array_kinds / sizeof array_kinds[0] : sizeof single_kinds / sizeof single_kinds[0];
    for (size_t index = 0; index < count; index++) {
        if (catalog_token_is(source, type, wiring_type_word(kinds[index]))) {
            *kind = kinds[index];
            return true;
        }
    }
    return false;
}

static bool array_open(const struct catalog_source *source, size_t index)
{
    return catalog_token_is(source, index, "[") && catalog_token_is(source, index + 1, "]") && catalog_token_is(source, index + 2, "=") &&
           catalog_token_is(source, index + 3, "{");
}

static bool shaped(const struct catalog_source *source, size_t type, struct wiring_match *found)
{
    bool pointers = catalog_token_is(source, type, "ev_system") && catalog_token_is(source, type + 1, "*") &&
                    catalog_token_is(source, type + 2, "const") && catalog_token_kind_is(source, type + 3, CATALOG_NAME) && array_open(source, type + 4);
    if (pointers) {
        *found = (struct wiring_match){WIRING_SYSTEMS, type + 3, type + 7, found->is_static};
        return true;
    }
    found->name = type + 1;
    if (!catalog_token_kind_is(source, type + 1, CATALOG_NAME)) {
        return false;
    }
    if (catalog_token_is(source, type + 2, "=") && catalog_token_is(source, type + 3, "{")) {
        found->open = type + 3;
        return kind_of(source, type, false, &found->kind);
    }
    found->open = type + 5;
    return array_open(source, type + 2) && kind_of(source, type, true, &found->kind);
}

static bool match(const struct catalog_source *source, size_t start, struct wiring_match *found)
{
    found->is_static = catalog_token_is(source, start, "static");
    size_t type = found->is_static ? start + 2 : start + 1;
    if (!catalog_token_is(source, type - 1, "const") || !shaped(source, type, found)) {
        return false;
    }
    return catalog_token_is(source, catalog_matching(source, found->open) + 1, ";");
}

static void add_object(struct wiring_scan *scan, size_t unit, const struct wiring_match *found)
{
    const struct catalog_source *source = &scan->catalog.units[unit].source;
    struct wiring_object *object = list_add(scan->catalog.work.arena, &scan->objects, sizeof *object);
    size_t close = catalog_matching(source, found->open);
    *object = (struct wiring_object){found->kind, source->tokens[found->name].text, found->is_static, {found->open + 1, close}, unit, found->name};
}

void wiring_objects_find(struct wiring_scan *scan, size_t unit)
{
    const struct catalog_unit *owner = &scan->catalog.units[unit];
    struct wiring_match found;
    for (size_t index = 0; index < owner->source.count; index++) {
        bool start = index == 0 || catalog_token_is(&owner->source, index - 1, ";") || catalog_token_is(&owner->source, index - 1, "}");
        if (start && owner->depths[index] == 0 && match(&owner->source, index, &found)) {
            add_object(scan, unit, &found);
        }
    }
}

bool wiring_is_object_at(const struct wiring_scan *scan, size_t unit, size_t place)
{
    const struct wiring_object *objects = scan->objects.items;
    for (size_t index = 0; index < scan->objects.count; index++) {
        if (objects[index].unit == unit && objects[index].place == place) {
            return true;
        }
    }
    return false;
}

static bool is_type_word(const struct catalog_source *source, size_t index)
{
    for (size_t kind = 0; kind < WIRING_KINDS; kind++) {
        if (catalog_token_is(source, index, wiring_type_word((enum wiring_kind)kind))) {
            return true;
        }
    }
    return false;
}

static bool defines_at(const struct catalog_source *source, size_t name)
{
    if (!catalog_token_kind_is(source, name, CATALOG_NAME)) {
        return false;
    }
    if (catalog_token_is(source, name + 1, "=")) {
        return true;
    }
    return catalog_token_is(source, name + 1, "[") && catalog_token_is(source, catalog_matching(source, name + 1) + 1, "=");
}

void wiring_forms_check(struct wiring_scan *scan, size_t unit)
{
    const struct catalog_unit *owner = &scan->catalog.units[unit];
    const struct catalog_source *source = &owner->source;
    for (size_t index = 0; index < source->count; index++) {
        if (!is_type_word(source, index)) {
            continue;
        }
        size_t name = index + 1;
        bool pointer = false;
        while (catalog_token_is(source, name, "const") || catalog_token_is(source, name, "*")) {
            pointer = pointer || catalog_token_is(source, name, "*");
            name++;
        }
        bool counted = owner->depths[index] == 0 || !pointer;
        if (counted && defines_at(source, name) && !wiring_is_object_at(scan, unit, name)) {
            wiring_finding(scan, "declaration-form", source->tokens[name].text, wiring_span_text(scan, unit, (struct catalog_span){index, name + 1}));
        }
    }
}

static size_t count_named(const struct wiring_scan *scan, size_t unit, struct text name, const struct wiring_object **last)
{
    const struct wiring_object *objects = scan->objects.items;
    size_t count = 0;
    for (size_t index = 0; index < scan->objects.count; index++) {
        if (objects[index].unit == unit && text_equal(objects[index].name, name)) {
            count++;
            *last = &objects[index];
        }
    }
    return count;
}

static const struct wiring_object *find_outside(const struct wiring_scan *scan, size_t unit, struct text name, enum wiring_kind kind)
{
    const struct wiring_object *found = NULL;
    size_t visible = 0;
    for (size_t other = 0; other < scan->catalog.unit_count; other++) {
        const struct wiring_object *candidate = NULL;
        size_t named = other == unit ? 0 : count_named(scan, other, name, &candidate);
        bool exported = named == 1 && !candidate->is_static && candidate->kind == kind;
        visible += exported ? 1 : 0;
        found = exported ? candidate : found;
    }
    return visible == 1 ? found : NULL;
}

const struct wiring_object *wiring_object_find(struct wiring_scan *scan, size_t unit, struct text name, enum wiring_kind kind)
{
    const struct wiring_object *found = NULL;
    size_t local = count_named(scan, unit, name, &found);
    if (local > 0) {
        return local == 1 && found->kind == kind ? found : NULL;
    }
    return find_outside(scan, unit, name, kind);
}
