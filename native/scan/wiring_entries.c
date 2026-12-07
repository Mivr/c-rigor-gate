#include "wiring.h"

#include <stdint.h>

static struct catalog_place place_of(struct wiring_reader *reader, struct catalog_span span)
{
    reader->scan->catalog.current = reader->object->name;
    reader->scan->catalog.current_index = SIZE_MAX;
    return (struct catalog_place){&reader->scan->catalog, reader->object->unit, span};
}

static bool object_name(struct wiring_scan *scan, const struct catalog_object *object, size_t member, struct text *name)
{
    struct catalog_reader *reader = arena_allocate(scan->catalog.work.arena, sizeof *reader);
    reader->scan = &scan->catalog;
    reader->object = object;
    reader->row = 0;
    return catalog_reader_open(reader, object->body) && catalog_read_string(reader, member, name);
}

bool wiring_read_catalog(struct wiring_reader *reader, size_t member, struct text *name)
{
    const struct catalog_object *object = NULL;
    if (!reader->given[member]) {
        wiring_finding(reader->scan, "value-form", reader->object->name, text_of(wiring_member_name(reader->kind, member)));
        return false;
    }
    return catalog_reference(place_of(reader, reader->spans[member]), OBJECT_CATALOG, &object) &&
           object_name(reader->scan, object, BOOK_NAME, name);
}

static bool slot_value(struct wiring_reader *reader, struct catalog_span span, struct json_value *slots)
{
    struct arena *arena = reader->scan->catalog.work.arena;
    const struct catalog_object *entry = NULL;
    struct text name = {"", 0};
    if (catalog_value_is_null(&reader->scan->catalog.units[reader->object->unit].source, span)) {
        json_append(arena, slots, json_new(arena, JSON_NULL));
        return true;
    }
    if (!catalog_reference(place_of(reader, span), OBJECT_ENTRY, &entry) || !object_name(reader->scan, entry, ENTRY_NAME, &name)) {
        return false;
    }
    json_append(arena, slots, json_string(arena, name));
    return true;
}

static bool slot_values(struct wiring_reader *reader, const struct catalog_object *array, struct json_value *slots)
{
    struct list parts = {NULL, 0, 0};
    const struct catalog_source *source = &reader->scan->catalog.units[array->unit].source;
    catalog_split_list(reader->scan->catalog.work.arena, source, array->body, &parts);
    const struct catalog_span *spans = parts.items;
    const struct wiring_object *module = reader->object;
    struct wiring_object holder = {WIRING_MODULE, array->name, array->is_static, array->body, array->unit, array->place};
    reader->object = &holder;
    bool good = true;
    for (size_t index = 0; good && index < parts.count; index++) {
        good = slot_value(reader, spans[index], slots);
    }
    reader->object = module;
    return good && wiring_slot_count(reader, &holder, parts.count);
}

bool wiring_read_slots(struct wiring_reader *reader, size_t member, struct json_value **slots)
{
    const struct catalog_object *array = NULL;
    *slots = json_new(reader->scan->catalog.work.arena, JSON_ARRAY);
    if (wiring_is_null(reader, member)) {
        return wiring_slot_count(reader, NULL, 0);
    }
    return catalog_reference(place_of(reader, reader->spans[member]), OBJECT_ENTRIES, &array) && slot_values(reader, array, *slots);
}
