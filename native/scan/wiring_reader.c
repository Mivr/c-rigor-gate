#include "wiring.h"

#include <string.h>

static const struct catalog_source *source_of(const struct wiring_reader *reader)
{
    return &reader->scan->catalog.units[reader->object->unit].source;
}

static bool refuse(struct wiring_reader *reader, const char *rule, struct catalog_span span)
{
    wiring_finding(reader->scan, rule, reader->object->name, wiring_span_text(reader->scan, reader->object->unit, span));
    return false;
}

static size_t member_named(enum wiring_kind kind, struct text name)
{
    size_t count = wiring_member_count(kind);
    size_t member = 0;
    while (member < count && !text_is(name, wiring_member_name(kind, member))) {
        member++;
    }
    return member;
}

static bool designated(struct wiring_reader *reader, struct catalog_span part)
{
    const struct catalog_source *source = source_of(reader);
    bool shaped = catalog_token_is(source, part.start, ".") && catalog_token_kind_is(source, part.start + 1, CATALOG_NAME) &&
                  catalog_token_is(source, part.start + 2, "=") && part.end > part.start + 3;
    size_t member = shaped ? member_named(reader->kind, source->tokens[part.start + 1].text) : WIRING_MEMBER_LIMIT;
    if (member >= wiring_member_count(reader->kind) || reader->given[member]) {
        return refuse(reader, "initializer-form", part);
    }
    reader->given[member] = true;
    reader->spans[member] = (struct catalog_span){part.start + 3, part.end};
    return true;
}

static bool styles(struct wiring_reader *reader, const struct list *parts, struct catalog_span body, size_t *named)
{
    const struct catalog_span *spans = parts->items;
    *named = 0;
    for (size_t index = 0; index < parts->count; index++) {
        *named += catalog_token_is(source_of(reader), spans[index].start, ".") ? 1 : 0;
    }
    if (*named != 0 && *named != parts->count) {
        return refuse(reader, "mixed-initializer", spans[0]);
    }
    if (*named == 0 && parts->count != wiring_member_count(reader->kind)) {
        return refuse(reader, "member-count", body);
    }
    return true;
}

bool wiring_open(struct wiring_reader *reader, struct catalog_span body)
{
    struct list parts = {NULL, 0, 0};
    size_t named = 0;
    memset(reader->given, 0, sizeof reader->given);
    memset(reader->spans, 0, sizeof reader->spans);
    catalog_split_list(reader->scan->catalog.work.arena, source_of(reader), body, &parts);
    const struct catalog_span *spans = parts.items;
    if (!styles(reader, &parts, body, &named)) {
        return false;
    }
    bool good = true;
    for (size_t index = 0; good && index < parts.count; index++) {
        if (named > 0) {
            good = designated(reader, spans[index]);
            continue;
        }
        reader->given[index] = true;
        reader->spans[index] = spans[index];
    }
    return good;
}

bool wiring_rows(struct wiring_scan *scan, const struct wiring_object *array, struct list *rows)
{
    const struct catalog_source *source = &scan->catalog.units[array->unit].source;
    struct list parts = {NULL, 0, 0};
    catalog_split_list(scan->catalog.work.arena, source, array->body, &parts);
    const struct catalog_span *spans = parts.items;
    for (size_t index = 0; index < parts.count; index++) {
        if (!catalog_is_group(source, spans[index], "{")) {
            wiring_finding(scan, "row-form", array->name, wiring_span_text(scan, array->unit, spans[index]));
            return false;
        }
        struct catalog_span *row = list_add(scan->catalog.work.arena, rows, sizeof *row);
        *row = (struct catalog_span){spans[index].start + 1, spans[index].end - 1};
    }
    return true;
}

void wiring_confirm(struct wiring_reader *reader, size_t member, unsigned long long value)
{
    struct arena *arena = reader->scan->catalog.work.arena;
    const char *name = wiring_member_name(reader->kind, member);
    struct buffer check;
    buffer_start(&check, arena);
    buffer_add_string(&check, "(__typeof__(((");
    buffer_add_string(&check, wiring_type_word(reader->kind));
    buffer_add_string(&check, " *)0)->");
    buffer_add_string(&check, name);
    buffer_add_string(&check, "))(");
    buffer_add_text(&check, wiring_span_text(reader->scan, reader->object->unit, reader->spans[member]));
    buffer_add_string(&check, ") == ");
    buffer_add_unsigned(&check, value);
    buffer_add_string(&check, "ULL");
    struct text subject = text_concat(arena, reader->object->name, text_concat(arena, text_of("."), text_of(name)));
    catalog_check_add(&reader->scan->catalog, reader->object->unit, buffer_text(&check), subject);
}

bool wiring_read_number(struct wiring_reader *reader, size_t member, unsigned long long limit, unsigned long long *value)
{
    struct catalog_number number = {false, 0};
    struct catalog_span span = reader->spans[member];
    if (!reader->given[member]) {
        *value = 0;
        return true;
    }
    if (!catalog_evaluate((struct catalog_place){&reader->scan->catalog, reader->object->unit, span}, &number) || number.negative ||
        number.magnitude > limit) {
        return refuse(reader, "value-form", span);
    }
    *value = number.magnitude;
    wiring_confirm(reader, member, *value);
    return true;
}

bool wiring_read_string(struct wiring_reader *reader, size_t member, struct text *value)
{
    const struct catalog_source *source = source_of(reader);
    struct catalog_span span = reader->spans[member];
    bool literal = reader->given[member] && span.end == span.start + 1 && catalog_token_kind_is(source, span.start, CATALOG_STRING);
    struct text spelled = literal ? source->tokens[span.start].text : text_of("");
    if (!literal || spelled.length < 2) {
        return refuse(reader, "value-form", span);
    }
    *value = (struct text){spelled.bytes + 1, spelled.length - 2};
    return true;
}

bool wiring_is_null(const struct wiring_reader *reader, size_t member)
{
    return !reader->given[member] || catalog_value_is_null(source_of(reader), reader->spans[member]);
}

bool wiring_read_reference(struct wiring_reader *reader, size_t member, enum wiring_kind kind, const struct wiring_object **found)
{
    const struct catalog_source *source = source_of(reader);
    struct catalog_span span = reader->spans[member];
    bool address = kind == WIRING_SYSTEM || kind == WIRING_MODULE;
    size_t name = address ? span.start + 1 : span.start;
    bool shaped = reader->given[member] && span.end == name + 1 && catalog_token_kind_is(source, name, CATALOG_NAME) &&
                  (!address || catalog_token_is(source, span.start, "&"));
    *found = shaped ? wiring_object_find(reader->scan, reader->object->unit, source->tokens[name].text, kind) : NULL;
    if (*found == NULL) {
        return refuse(reader, shaped ? "symbol-not-found" : "value-form", span);
    }
    return true;
}
