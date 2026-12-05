#include "catalog.h"

#include <string.h>

enum { QUOTE_ESCAPE = 92 };

enum row_key { KEY_NAME, KEY_LAYOUT, KEY_EXTERNAL, KEY_TAIL_MAX, KEY_RANGES, KEY_TAIL, KEY_TAIL_RECORD, KEY_TAIL_COUNT, KEY_COUNT };

static const char *const key_names[KEY_COUNT] = {"name", "layout", "external", "tail_max", "ranges", "tail", "tail_record", "tail_count"};

struct row_members {
    struct catalog_span values[KEY_COUNT];
    bool given[KEY_COUNT];
};

static struct catalog_span inner(struct catalog_span group)
{
    return (struct catalog_span){group.start + 1, group.end - 1};
}

static bool is_name_token(const struct catalog_source *source, size_t index)
{
    return catalog_token_kind_is(source, index, CATALOG_NAME);
}

bool catalog_literal_string(struct catalog_scan *scan, struct catalog_span span, struct text *value)
{
    const struct catalog_source *source = &scan->source;
    if (span.end != span.start + 1 || !catalog_token_kind_is(source, span.start, CATALOG_STRING)) {
        return false;
    }
    struct text quoted = source->tokens[span.start].text;
    struct text inside = {quoted.bytes + 1, quoted.length - 2};
    if (memchr(inside.bytes, QUOTE_ESCAPE, inside.length) != NULL) {
        return false;
    }
    *value = inside;
    return true;
}

bool catalog_literal_number(struct catalog_scan *scan, struct catalog_span span, struct catalog_number *number)
{
    const struct catalog_source *source = &scan->source;
    if (catalog_is_group(source, span, "(")) {
        span = inner(span);
    }
    bool negative = catalog_token_is(source, span.start, "-");
    size_t digits = negative ? span.start + 1 : span.start;
    if (span.end != digits + 1 || !catalog_token_kind_is(source, digits, CATALOG_NUMBER)) {
        return false;
    }
    bool read = catalog_number_read(source->tokens[digits].text, number);
    number->negative = negative;
    return read;
}

static int key_of(struct text name)
{
    for (int key = 0; key < KEY_COUNT; key++) {
        if (text_is(name, key_names[key])) {
            return key;
        }
    }
    return -1;
}

static void member_read(struct catalog_scan *scan, struct catalog_span span, struct row_members *members)
{
    const struct catalog_source *source = &scan->source;
    bool designated = catalog_token_is(source, span.start, ".") && is_name_token(source, span.start + 1) &&
                      catalog_token_is(source, span.start + 2, "=") && span.end > span.start + 3;
    if (!designated) {
        catalog_finding(scan, "descriptor-not-designated", text_of(""), text_of(""));
        return;
    }
    struct text name = source->tokens[span.start + 1].text;
    int key = key_of(name);
    if (key < 0 || members->given[key]) {
        catalog_finding(scan, key < 0 ? "descriptor-unknown-key" : "descriptor-key-twice", name, text_of(""));
        return;
    }
    members->given[key] = true;
    members->values[key] = (struct catalog_span){span.start + 3, span.end};
}

static void read_text_key(struct catalog_scan *scan, const struct row_members *members, int key, struct text *value)
{
    if (!members->given[key]) {
        catalog_finding(scan, "descriptor-missing-key", text_of(key_names[key]), text_of(""));
    } else if (!catalog_literal_string(scan, members->values[key], value)) {
        catalog_finding(scan, "descriptor-not-literal", text_of(key_names[key]), text_of(""));
    }
}

static void read_optional_text(struct catalog_scan *scan, const struct row_members *members, int key, struct text *value)
{
    if (members->given[key] && !catalog_literal_string(scan, members->values[key], value)) {
        catalog_finding(scan, "descriptor-not-literal", text_of(key_names[key]), text_of(""));
    }
}

static bool read_number_key(struct catalog_scan *scan, const struct row_members *members, int key, unsigned long long *value)
{
    struct catalog_number number = {false, 0};
    if (!catalog_literal_number(scan, members->values[key], &number) || (number.negative && number.magnitude > 0)) {
        catalog_finding(scan, "descriptor-not-literal", text_of(key_names[key]), text_of(""));
        return false;
    }
    *value = number.magnitude;
    return true;
}

static void read_external(struct catalog_scan *scan, const struct row_members *members, struct catalog_row *row)
{
    unsigned long long value = 0;
    if (!members->given[KEY_EXTERNAL]) {
        catalog_finding(scan, "descriptor-missing-key", text_of("external"), text_of(""));
        return;
    }
    if (!read_number_key(scan, members, KEY_EXTERNAL, &value)) {
        return;
    }
    if (value > 1) {
        catalog_finding(scan, "descriptor-not-boolean", text_of("external"), text_of(""));
        return;
    }
    row->external = value == 1;
    row->has_external = true;
}

static struct text name_peek(struct catalog_scan *scan, const struct list *parts)
{
    const struct catalog_source *source = &scan->source;
    const struct catalog_span *spans = parts->items;
    struct text name = {"", 0};
    for (size_t i = 0; i < parts->count; i++) {
        struct catalog_span value = {spans[i].start + 3, spans[i].end};
        bool named = catalog_token_is(source, spans[i].start, ".") && catalog_token_is(source, spans[i].start + 1, "name") &&
                     catalog_token_is(source, spans[i].start + 2, "=");
        if (named && catalog_literal_string(scan, value, &name)) {
            return name;
        }
    }
    return (struct text){"", 0};
}

struct text catalog_row_name(struct catalog_scan *scan, struct catalog_span span)
{
    struct list parts = {NULL, 0, 0};
    if (!catalog_is_group(&scan->source, span, "{")) {
        return (struct text){"", 0};
    }
    catalog_split(scan, inner(span), ",", &parts);
    return name_peek(scan, &parts);
}

void catalog_row_read(struct catalog_scan *scan, struct catalog_span span, struct catalog_row *row)
{
    struct list parts = {NULL, 0, 0};
    struct row_members members;
    memset(&members, 0, sizeof members);
    catalog_split(scan, inner(span), ",", &parts);
    const struct catalog_span *spans = parts.items;
    scan->current = name_peek(scan, &parts);
    for (size_t i = 0; i < parts.count; i++) {
        member_read(scan, spans[i], &members);
    }
    read_text_key(scan, &members, KEY_NAME, &row->name);
    read_text_key(scan, &members, KEY_LAYOUT, &row->layout);
    read_external(scan, &members, row);
    row->has_tail_max = members.given[KEY_TAIL_MAX] && read_number_key(scan, &members, KEY_TAIL_MAX, &row->tail_max);
    if (members.given[KEY_RANGES]) {
        catalog_ranges_read(scan, members.values[KEY_RANGES], row);
    }
    read_optional_text(scan, &members, KEY_TAIL, &row->tail_kind);
    read_optional_text(scan, &members, KEY_TAIL_RECORD, &row->tail_record);
    read_optional_text(scan, &members, KEY_TAIL_COUNT, &row->tail_count);
}

static void range_read(struct catalog_scan *scan, struct catalog_span span, struct catalog_row *row)
{
    struct list parts = {NULL, 0, 0};
    struct catalog_range range;
    memset(&range, 0, sizeof range);
    if (catalog_is_group(&scan->source, span, "{")) {
        catalog_split(scan, inner(span), ",", &parts);
    }
    const struct catalog_span *spans = parts.items;
    bool read = parts.count == 3 && catalog_literal_string(scan, spans[0], &range.field) &&
                catalog_literal_number(scan, spans[1], &range.low) && catalog_literal_number(scan, spans[2], &range.high);
    if (!read) {
        catalog_finding(scan, "descriptor-not-literal", text_of("ranges"), text_of(""));
        return;
    }
    struct catalog_range *kept = list_add(scan->work.arena, &row->ranges, sizeof *kept);
    *kept = range;
}

void catalog_ranges_read(struct catalog_scan *scan, struct catalog_span span, struct catalog_row *row)
{
    struct list parts = {NULL, 0, 0};
    if (!catalog_is_group(&scan->source, span, "{")) {
        catalog_finding(scan, "descriptor-not-literal", text_of("ranges"), text_of(""));
        return;
    }
    catalog_split(scan, inner(span), ",", &parts);
    const struct catalog_span *spans = parts.items;
    for (size_t i = 0; i < parts.count; i++) {
        range_read(scan, spans[i], row);
    }
}
