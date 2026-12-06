#include "catalog.h"

static bool offset_form(const struct catalog_source *source, struct catalog_span span, struct catalog_row *row)
{
    bool shaped = catalog_token_is(source, span.start, "__builtin_offsetof") && catalog_token_is(source, span.start + 1, "(") &&
                  catalog_matching(source, span.start + 1) == span.end - 1;
    size_t comma = span.start + 2;
    while (shaped && comma < span.end && !catalog_token_is(source, comma, ",")) {
        comma++;
    }
    row->layout = (struct catalog_span){span.start + 2, comma};
    row->member = (struct text){"", 0};
    return shaped && comma + 1 < span.end - 1;
}

static void read_names(struct catalog_reader *reader, struct catalog_row *row)
{
    const struct catalog_source *source = &reader->scan->units[reader->object->unit].source;
    struct catalog_span offset = reader->spans[FIELD_OFFSET];
    catalog_read_string(reader, FIELD_NAME, &row->name);
    if (!reader->given[FIELD_OFFSET] || !offset_form(source, offset, row)) {
        catalog_finding(reader->scan, "offset-form", row->name, catalog_span_text(reader->scan->work.arena, source, offset));
        return;
    }
    row->member = catalog_span_text(reader->scan->work.arena, source, (struct catalog_span){row->layout.end + 1, offset.end - 1});
}

static void read_numbers(struct catalog_reader *reader, struct catalog_row *row)
{
    struct catalog_number bounded = {false, 0};
    unsigned scalar = 0;
    unsigned role = 0;
    catalog_read_word(reader, FIELD_SCALAR, &scalar);
    catalog_read_word(reader, FIELD_ROLE, &role);
    row->scalar = (enum catalog_scalar)scalar;
    row->role = (enum catalog_role)role;
    if (row->member.length > 0) {
        catalog_read_unsigned(reader, FIELD_OFFSET, &row->offset);
    }
    catalog_read_unsigned(reader, FIELD_COUNT, &row->count);
    catalog_read_number(reader, FIELD_BOUNDED, &bounded);
    row->bounded = bounded.magnitude != 0;
    catalog_read_number(reader, FIELD_LOW, &row->low);
    catalog_read_number(reader, FIELD_HIGH, &row->high);
}

static void read_row(struct catalog_reader *reader, struct catalog_span span, struct catalog_row *row)
{
    struct catalog_scan *scan = reader->scan;
    const struct catalog_source *source = &scan->units[reader->object->unit].source;
    *row = (struct catalog_row){{"", 0}, SCALAR_NONE, ROLE_PLAIN, 0, 0, false, {false, 0}, {false, 0}, {0, 0}, {"", 0}};
    if (!catalog_is_group(source, span, "{")) {
        catalog_finding(scan, "initializer-form", text_of(""), catalog_span_text(scan->work.arena, source, span));
        return;
    }
    if (!catalog_reader_open(reader, (struct catalog_span){span.start + 1, span.end - 1})) {
        return;
    }
    read_names(reader, row);
    read_numbers(reader, row);
}

void catalog_rows_read(struct catalog_scan *scan, const struct catalog_object *array, struct catalog_part *part)
{
    const struct catalog_source *source = &scan->units[array->unit].source;
    struct list elements = {NULL, 0, 0};
    catalog_split_list(scan->work.arena, source, array->body, &elements);
    const struct catalog_span *spans = elements.items;
    part->count = elements.count;
    part->rows = arena_allocate(scan->work.arena, (elements.count + 1) * sizeof *part->rows);
    for (size_t i = 0; i < elements.count; i++) {
        struct catalog_reader reader = {scan, array, i, {{0, 0}}, {false}};
        read_row(&reader, spans[i], &part->rows[i]);
    }
    catalog_check_array(scan, array, elements.count);
}
