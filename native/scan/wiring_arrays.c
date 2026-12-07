#include "wiring.h"

static const unsigned long long count_limit = 65535;

static bool refuse(struct wiring_reader *reader, const char *rule, size_t member)
{
    struct text spelled = wiring_span_text(reader->scan, reader->object->unit, reader->spans[member]);
    wiring_finding(reader->scan, rule, reader->object->name, spelled);
    return false;
}

static bool is_count_idiom(const struct catalog_source *source, struct catalog_span span, struct text array)
{
    static const char *const words[] = {"sizeof", "", "/", "sizeof", "", "[", "0", "]"};
    bool idiom = span.end == span.start + sizeof words / sizeof words[0];
    for (size_t index = 0; idiom && index < sizeof words / sizeof words[0]; index++) {
        struct text token = source->tokens[span.start + index].text;
        idiom = words[index][0] == '\0' ? text_equal(token, array) : text_is(token, words[index]);
    }
    return idiom;
}

static void confirm_length(struct wiring_scan *scan, const struct wiring_object *array, size_t length)
{
    struct buffer check;
    buffer_start(&check, scan->catalog.work.arena);
    buffer_add_string(&check, "sizeof ");
    buffer_add_text(&check, array->name);
    buffer_add_string(&check, " / sizeof ");
    buffer_add_text(&check, array->name);
    buffer_add_string(&check, "[0] == ");
    buffer_add_unsigned(&check, length);
    catalog_check_add(&scan->catalog, array->unit, buffer_text(&check), text_concat(scan->catalog.work.arena, array->name, text_of(" length")));
}

static bool count_is(struct wiring_reader *reader, size_t member, const struct wiring_object *array, size_t length)
{
    const struct catalog_source *source = &reader->scan->catalog.units[reader->object->unit].source;
    unsigned long long count = 0;
    if (length > count_limit) {
        return refuse(reader, "count-mismatch", member);
    }
    if (array != NULL) {
        confirm_length(reader->scan, array, length);
    }
    if (array != NULL && reader->given[member] && is_count_idiom(source, reader->spans[member], array->name)) {
        wiring_confirm(reader, member, length);
        return true;
    }
    if (!wiring_read_number(reader, member, count_limit, &count)) {
        return false;
    }
    return count == length || refuse(reader, "count-mismatch", member);
}

bool wiring_slot_count(struct wiring_reader *reader, const struct wiring_object *array, size_t length)
{
    return count_is(reader, MODULE_SLOT_COUNT, array, length);
}

static bool element_rows(struct wiring_scan *scan, const struct wiring_object *object, struct list *rows)
{
    const struct catalog_source *source = &scan->catalog.units[object->unit].source;
    if (object->kind != WIRING_SYSTEMS) {
        return wiring_rows(scan, object, rows);
    }
    catalog_split_list(scan->catalog.work.arena, source, object->body, rows);
    return true;
}

bool wiring_read_array(struct wiring_reader *reader, size_t member, enum wiring_kind kind, struct wiring_array *array)
{
    array->object = NULL;
    array->rows = (struct list){NULL, 0, 0};
    if (wiring_is_null(reader, member)) {
        return count_is(reader, member + 1, NULL, 0);
    }
    return wiring_read_reference(reader, member, kind, &array->object) && element_rows(reader->scan, array->object, &array->rows) &&
           count_is(reader, member + 1, array->object, array->rows.count);
}

static struct wiring_reader *reader_at(struct wiring_scan *scan, const struct wiring_object *object, enum wiring_kind kind, struct catalog_span body)
{
    struct wiring_reader *reader = arena_allocate(scan->catalog.work.arena, sizeof *reader);
    reader->scan = scan;
    reader->object = object;
    reader->kind = kind;
    return wiring_open(reader, body) ? reader : NULL;
}

struct wiring_reader *wiring_row_open(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    const struct catalog_span *rows = array->rows.items;
    return reader_at(scan, array->object, array->object->kind, rows[row]);
}

struct wiring_reader *wiring_reader_new(struct wiring_scan *scan, const struct wiring_object *object, enum wiring_kind kind)
{
    return reader_at(scan, object, kind, object->body);
}
