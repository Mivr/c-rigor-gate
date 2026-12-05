#include "catalog.h"

struct measure {
    size_t offset;
    size_t alignment;
    const struct catalog_field *tail;
};

static struct text spelled_numbers(struct arena *arena, const char *first, size_t value, size_t other)
{
    struct buffer spelled;
    buffer_start(&spelled, arena);
    buffer_add_string(&spelled, first);
    buffer_add_unsigned(&spelled, value);
    buffer_add_string(&spelled, ", alignment ");
    buffer_add_unsigned(&spelled, other);
    return buffer_text(&spelled);
}

static void place_field(struct catalog_scan *scan, struct catalog_field *field, struct measure *measure)
{
    size_t alignment = field->alignment;
    if (measure->offset % alignment != 0) {
        catalog_finding(scan, "implicit-padding", field->name, spelled_numbers(scan->work.arena, "offset ", measure->offset, alignment));
        measure->offset += alignment - measure->offset % alignment;
    }
    field->offset = measure->offset;
    measure->offset += field->size;
    measure->alignment = alignment > measure->alignment ? alignment : measure->alignment;
}

static void check_end(struct catalog_scan *scan, const struct measure *measure, size_t fields)
{
    if (fields == 0) {
        catalog_finding(scan, "empty-fixed-part", text_of(""), text_of(""));
    }
    if (measure->offset % measure->alignment != 0) {
        catalog_finding(scan, "implicit-padding", text_of(""), spelled_numbers(scan->work.arena, "end ", measure->offset, measure->alignment));
    }
    if (measure->tail != NULL && measure->offset % measure->tail->alignment != 0) {
        struct text detail = spelled_numbers(scan->work.arena, "offset ", measure->offset, measure->tail->alignment);
        catalog_finding(scan, "implicit-padding", measure->tail->name, detail);
    }
}

static void check_tail_keys(struct catalog_scan *scan, const struct catalog_row *row, const struct measure *measure)
{
    if (measure->tail != NULL && (!row->has_tail_max || row->tail_max == 0)) {
        catalog_finding(scan, "tail-without-maximum", measure->tail->name, text_of(""));
    }
    if (measure->tail == NULL && row->has_tail_max) {
        catalog_finding(scan, "maximum-without-tail", text_of("tail_max"), text_of(""));
    }
}

static void report_size(struct catalog_scan *scan, unsigned long long amount, const char *unit)
{
    struct buffer spelled;
    buffer_start(&spelled, scan->work.arena);
    buffer_add_unsigned(&spelled, amount);
    buffer_add_string(&spelled, unit);
    catalog_finding(scan, "too-large", text_of(""), buffer_text(&spelled));
}

static void check_size(struct catalog_scan *scan, const struct catalog_row *row, const struct measure *measure)
{
    check_tail_keys(scan, row, measure);
    unsigned long long fixed_total = CATALOG_HEADER_BYTES + (unsigned long long)measure->offset;
    if (measure->tail == NULL || !row->has_tail_max) {
        if (fixed_total > CATALOG_EVENT_LIMIT) {
            report_size(scan, fixed_total, " bytes");
        }
        return;
    }
    if (row->tail_max > CATALOG_EVENT_LIMIT) {
        report_size(scan, row->tail_max, " tail elements");
        return;
    }
    unsigned long long total = fixed_total + row->tail_max * measure->tail->size;
    if (total > CATALOG_EVENT_LIMIT) {
        report_size(scan, total, " bytes");
    }
}

static size_t place_fields(struct catalog_scan *scan, struct catalog_entry *entry, struct measure *measure)
{
    struct catalog_field *fields = entry->fields.items;
    size_t fixed = 0;
    for (size_t i = 0; i < entry->fields.count; i++) {
        if (i > 0 && fields[i - 1].is_tail) {
            catalog_finding(scan, "tail-not-last", fields[i - 1].name, text_of(""));
        }
        if (fields[i].is_tail && entry->is_record) {
            catalog_finding(scan, "tail-record", fields[i].name, text_of("the record has a tail"));
        }
        if (fields[i].is_tail) {
            fields[i].offset = measure->offset;
            measure->tail = &fields[i];
            continue;
        }
        place_field(scan, &fields[i], measure);
        fixed++;
    }
    return fixed;
}

void catalog_layout_measure(struct catalog_scan *scan, struct catalog_entry *entry)
{
    struct measure measure = {0, 1, NULL};
    size_t fixed = place_fields(scan, entry, &measure);
    check_end(scan, &measure, fixed);
    if (!entry->is_record) {
        check_size(scan, &entry->row, &measure);
    }
    entry->fixed_size = measure.offset;
    bool wider = measure.tail != NULL && measure.tail->alignment > measure.alignment;
    entry->alignment = wider ? measure.tail->alignment : measure.alignment;
}

static void check_range(struct catalog_scan *scan, const struct catalog_entry *entry, const struct catalog_range *range)
{
    const struct catalog_field *fields = entry->fields.items;
    const struct catalog_field *field = NULL;
    for (size_t i = 0; i < entry->fields.count; i++) {
        field = text_equal(fields[i].name, range->field) ? &fields[i] : field;
    }
    if (field == NULL || field->is_tail || field->is_array) {
        catalog_finding(scan, "range-field", range->field, text_of(field == NULL ? "no such field" : "not one integer"));
        return;
    }
    struct catalog_number low;
    struct catalog_number high;
    catalog_element_bounds(field->element, &low, &high);
    if (catalog_number_compare(range->low, range->high) > 0) {
        catalog_finding(scan, "range-reversed", range->field, text_of(""));
    } else if (catalog_number_compare(range->low, low) < 0 || catalog_number_compare(range->high, high) > 0) {
        catalog_finding(scan, "range-outside-type", range->field, field->element);
    }
}

void catalog_ranges_check(struct catalog_scan *scan, const struct catalog_entry *entry)
{
    const struct catalog_range *ranges = entry->row.ranges.items;
    for (size_t i = 0; i < entry->row.ranges.count; i++) {
        bool twice = false;
        for (size_t j = 0; j < i; j++) {
            twice = twice || text_equal(ranges[i].field, ranges[j].field);
        }
        if (twice) {
            catalog_finding(scan, "range-twice", ranges[i].field, text_of(""));
            continue;
        }
        check_range(scan, entry, &ranges[i]);
    }
}
