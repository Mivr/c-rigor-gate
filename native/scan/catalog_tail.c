#include "catalog.h"

#include "pytext.h"

static const char *const tail_kinds[] = {"text", "bytes", "records"};

struct text catalog_layout_type(struct arena *arena, const struct catalog_layout *layout)
{
    return layout->is_tag ? text_concat(arena, text_of("struct "), layout->name) : layout->name;
}

void catalog_record_read(struct catalog_scan *scan, struct catalog_entry *entry)
{
    scan->record = NULL;
    if (entry->row.tail_record.bytes == NULL) {
        return;
    }
    const struct catalog_layout *layout = catalog_layout_named(scan, entry->row.tail_record);
    if (layout == NULL) {
        return;
    }
    struct catalog_entry *record = arena_allocate(scan->work.arena, sizeof *record);
    *record = (struct catalog_entry){.is_record = true, .layout_type = catalog_layout_type(scan->work.arena, layout)};
    size_t before = scan->findings->count;
    catalog_fields_read(scan, layout, record);
    if (scan->findings->count == before) {
        catalog_layout_measure(scan, record);
    }
    if (scan->findings->count == before) {
        entry->record = record;
        scan->record = record;
    }
}

static bool names_record(const struct catalog_source *source, struct catalog_span span, struct text record, size_t *after)
{
    bool tagged = catalog_token_is(source, span.start, "struct");
    size_t name = tagged ? span.start + 1 : span.start;
    *after = name + 1;
    return name < span.end && catalog_token_kind_is(source, name, CATALOG_NAME) && text_equal(source->tokens[name].text, record);
}

static bool is_tail_declarator(const struct catalog_source *source, size_t index, size_t end)
{
    return index + 3 == end && catalog_token_kind_is(source, index, CATALOG_NAME) && catalog_token_is(source, index + 1, "[") &&
           catalog_token_is(source, index + 2, "]");
}

bool catalog_record_declaration(struct catalog_scan *scan, struct catalog_span span, struct catalog_entry *entry)
{
    const struct catalog_source *source = &scan->source;
    size_t after = 0;
    if (entry->is_record || entry->row.tail_record.bytes == NULL || !names_record(source, span, entry->row.tail_record, &after)) {
        return false;
    }
    if (!is_tail_declarator(source, after, span.end) || scan->record == NULL) {
        struct text detail = text_of(scan->record == NULL ? "the record is not readable" : "the record type is only for the tail");
        catalog_finding(scan, "tail-record", entry->row.tail_record, detail);
        return true;
    }
    const struct catalog_entry *record = scan->record;
    struct catalog_field *field = list_add(scan->work.arena, &entry->fields, sizeof *field);
    *field = (struct catalog_field){source->tokens[after].text, entry->row.tail_record, entry->row.tail_record, record->fixed_size,
                                    record->alignment, 1, 0, record->fixed_size, true, false, true};
    return true;
}

static void check_without_tail(struct catalog_scan *scan, const struct catalog_row *row)
{
    const struct text given[] = {row->tail_kind, row->tail_record, row->tail_count};
    const char *const keys[] = {"tail", "tail_record", "tail_count"};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (given[i].bytes != NULL) {
            catalog_finding(scan, "tail-key-without-tail", text_of(keys[i]), text_of(""));
        }
    }
}

static bool is_known_kind(struct text kind)
{
    for (size_t i = 0; i < sizeof tail_kinds / sizeof tail_kinds[0]; i++) {
        if (text_is(kind, tail_kinds[i])) {
            return true;
        }
    }
    return false;
}

static void check_kind(struct catalog_scan *scan, const struct catalog_row *row, const struct catalog_field *tail)
{
    bool bytes = !tail->is_record && text_is(tail->spelling, "uint8_t");
    if (row->tail_kind.bytes == NULL || !is_known_kind(row->tail_kind)) {
        catalog_finding(scan, "tail-kind", tail->name, row->tail_kind.bytes == NULL ? text_of("missing") : row->tail_kind);
    } else if (!text_is(row->tail_kind, "records") && !bytes) {
        catalog_finding(scan, "tail-kind", tail->name, text_of("text and bytes need a uint8_t tail"));
    } else if (text_is(row->tail_kind, "records") && bytes) {
        catalog_finding(scan, "tail-kind", tail->name, text_of("a uint8_t tail is text or bytes"));
    }
}

static void check_record_key(struct catalog_scan *scan, const struct catalog_row *row, const struct catalog_field *tail)
{
    if (row->tail_record.bytes != NULL && !text_is(row->tail_kind, "records")) {
        catalog_finding(scan, "tail-record", row->tail_record, text_of("only with records"));
    } else if (row->tail_record.bytes != NULL && !tail->is_record) {
        catalog_finding(scan, "tail-record", row->tail_record, text_of("the tail is not of the record type"));
    }
}

static const struct catalog_field *count_field(const struct catalog_entry *entry)
{
    const struct catalog_field *fields = entry->fields.items;
    for (size_t i = 0; i < entry->fields.count; i++) {
        if (!fields[i].is_tail && text_equal(fields[i].name, entry->row.tail_count)) {
            return &fields[i];
        }
    }
    return NULL;
}

static const char *count_problem(const struct catalog_entry *entry, const struct catalog_field *field)
{
    if (field == NULL) {
        return "no such field";
    }
    if (field->is_array) {
        return "not one integer";
    }
    if (!text_starts_with(field->element, text_of("uint"))) {
        return "signed";
    }
    struct catalog_number low;
    struct catalog_number high;
    catalog_element_bounds(field->element, &low, &high);
    return high.magnitude < entry->row.tail_max ? "too small for tail_max" : NULL;
}

static void check_count(struct catalog_scan *scan, const struct catalog_entry *entry, const struct catalog_field *tail)
{
    if (entry->row.tail_count.bytes == NULL) {
        catalog_finding(scan, "tail-count", tail->name, text_of("missing"));
        return;
    }
    const char *problem = count_problem(entry, count_field(entry));
    if (problem != NULL) {
        catalog_finding(scan, "tail-count", entry->row.tail_count, text_of(problem));
    }
}

void catalog_tail_check(struct catalog_scan *scan, const struct catalog_entry *entry)
{
    const struct catalog_field *fields = entry->fields.items;
    const struct catalog_field *tail = NULL;
    for (size_t i = 0; i < entry->fields.count; i++) {
        tail = fields[i].is_tail ? &fields[i] : tail;
    }
    if (tail == NULL) {
        check_without_tail(scan, &entry->row);
        return;
    }
    check_kind(scan, &entry->row, tail);
    check_record_key(scan, &entry->row, tail);
    check_count(scan, entry, tail);
}
