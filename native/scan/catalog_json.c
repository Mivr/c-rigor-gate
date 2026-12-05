#include "catalog.h"

#include <stdint.h>

static struct json_value *text_or_null(struct arena *arena, struct text value)
{
    return value.length > 0 ? json_string(arena, value) : json_new(arena, JSON_NULL);
}

void catalog_finding(struct catalog_scan *scan, const char *rule, struct text field, struct text detail)
{
    struct arena *arena = scan->work.arena;
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    bool in_entry = scan->current_index != SIZE_MAX;
    json_put_literal(arena, finding, "rule", json_string(arena, text_of(rule)));
    json_put_literal(arena, finding, "index", in_entry ? json_integer(arena, (long long)scan->current_index) : json_new(arena, JSON_NULL));
    json_put_literal(arena, finding, "entry", text_or_null(arena, scan->current));
    json_put_literal(arena, finding, "field", text_or_null(arena, field));
    json_put_literal(arena, finding, "detail", text_or_null(arena, detail));
    json_append(arena, scan->findings, finding);
}

static struct json_value *field_json(struct arena *arena, const struct catalog_field *field)
{
    struct json_value *object = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, object, "name", json_string(arena, field->name));
    json_put_literal(arena, object, "type", json_string(arena, field->spelling));
    json_put_literal(arena, object, "offset", json_integer(arena, (long long)field->offset));
    json_put_literal(arena, object, "size", json_integer(arena, (long long)field->size));
    return object;
}

static struct json_value *record_json(struct arena *arena, const struct catalog_entry *record)
{
    if (record == NULL) {
        return json_new(arena, JSON_NULL);
    }
    struct json_value *object = json_new(arena, JSON_OBJECT);
    struct json_value *fields = json_new(arena, JSON_ARRAY);
    const struct catalog_field *items = record->fields.items;
    for (size_t i = 0; i < record->fields.count; i++) {
        json_append(arena, fields, field_json(arena, &items[i]));
    }
    json_put_literal(arena, object, "type", json_string(arena, record->layout_type));
    json_put_literal(arena, object, "size", json_integer(arena, (long long)record->fixed_size));
    json_put_literal(arena, object, "alignment", json_integer(arena, (long long)record->alignment));
    json_put_literal(arena, object, "fields", fields);
    return object;
}

static struct json_value *tail_json(struct arena *arena, const struct catalog_field *tail, const struct catalog_entry *entry)
{
    const struct catalog_row *row = &entry->row;
    if (tail == NULL) {
        return json_new(arena, JSON_NULL);
    }
    struct json_value *object = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, object, "name", json_string(arena, tail->name));
    json_put_literal(arena, object, "type", json_string(arena, tail->spelling));
    json_put_literal(arena, object, "offset", json_integer(arena, (long long)tail->offset));
    json_put_literal(arena, object, "element_size", json_integer(arena, (long long)tail->size));
    json_put_literal(arena, object, "max", json_integer(arena, (long long)row->tail_max));
    json_put_literal(arena, object, "kind", text_or_null(arena, row->tail_kind));
    json_put_literal(arena, object, "count_field", text_or_null(arena, row->tail_count));
    json_put_literal(arena, object, "record", record_json(arena, entry->record));
    return object;
}

static struct json_value *ranges_json(struct arena *arena, const struct catalog_row *row)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    const struct catalog_range *ranges = row->ranges.items;
    for (size_t i = 0; i < row->ranges.count; i++) {
        struct json_value *object = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, object, "field", json_string(arena, ranges[i].field));
        json_put_literal(arena, object, "min", json_string(arena, catalog_number_text(arena, ranges[i].low)));
        json_put_literal(arena, object, "max", json_string(arena, catalog_number_text(arena, ranges[i].high)));
        json_append(arena, array, object);
    }
    return array;
}

static struct json_value *fields_json(struct arena *arena, const struct catalog_entry *entry, const struct catalog_field **tail)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    const struct catalog_field *fields = entry->fields.items;
    for (size_t i = 0; i < entry->fields.count; i++) {
        *tail = fields[i].is_tail ? &fields[i] : *tail;
        if (!fields[i].is_tail) {
            json_append(arena, array, field_json(arena, &fields[i]));
        }
    }
    return array;
}

struct json_value *catalog_entry_json(struct arena *arena, const struct catalog_entry *entry, size_t index)
{
    const struct catalog_field *tail = NULL;
    struct json_value *object = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, object, "index", json_integer(arena, (long long)index));
    json_put_literal(arena, object, "name", text_or_null(arena, entry->row.name));
    json_put_literal(arena, object, "layout", text_or_null(arena, entry->row.layout));
    json_put_literal(arena, object, "layout_type", text_or_null(arena, entry->layout_type));
    json_put_literal(arena, object, "external", entry->row.has_external ? json_boolean(arena, entry->row.external) : json_new(arena, JSON_NULL));
    json_put_literal(arena, object, "fields", fields_json(arena, entry, &tail));
    json_put_literal(arena, object, "fixed_size", json_integer(arena, (long long)entry->fixed_size));
    json_put_literal(arena, object, "alignment", json_integer(arena, (long long)entry->alignment));
    json_put_literal(arena, object, "tail", tail_json(arena, tail, entry));
    json_put_literal(arena, object, "ranges", ranges_json(arena, &entry->row));
    json_put_literal(arena, object, "hash", text_or_null(arena, entry->hash));
    json_put_literal(arena, object, "chain", text_or_null(arena, entry->chain));
    return object;
}
