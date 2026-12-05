#include "catalog.h"

#include "arguments.h"
#include "file_io.h"
#include "sha256.h"
#include "tool.h"

#include <stdint.h>
#include <string.h>

enum catalog_option { SCOPE, INPUT, OUTPUT, OPTION_COUNT };

enum { NAME_LIMIT = 128, SCOPE_LIMIT = 256, FIRST_VISIBLE = 33, LAST_VISIBLE = 126 };

static const struct option option_table[OPTION_COUNT] = {
    [SCOPE] = {"--scope", 1, true, {NULL, 0, 0}},
    [INPUT] = {"--in", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

static bool is_name_character(char symbol)
{
    return (symbol >= 'a' && symbol <= 'z') || (symbol >= '0' && symbol <= '9') || symbol == '_' || symbol == '.';
}

static bool is_name_form(struct text name)
{
    bool good = name.length > 0 && name.length <= NAME_LIMIT && name.bytes[0] >= 'a' && name.bytes[0] <= 'z';
    for (size_t i = 0; good && i < name.length; i++) {
        good = is_name_character(name.bytes[i]);
    }
    return good;
}

static void check_name(struct catalog_scan *scan, const struct catalog_entry *entry)
{
    if (entry->row.name.bytes == NULL) {
        return;
    }
    if (!is_name_form(entry->row.name)) {
        catalog_finding(scan, "name-form", text_of(""), entry->row.name);
    }
    size_t position = text_set_position(&scan->names, entry->row.name);
    if (position >= scan->names.count) {
        return;
    }
    if (scan->seen[position]) {
        catalog_finding(scan, "name-twice", text_of(""), entry->row.name);
    }
    scan->seen[position] = true;
}

static void collect_names(struct catalog_scan *scan, const struct list *parts)
{
    const struct catalog_span *spans = parts->items;
    struct text *names = arena_allocate(scan->work.arena, (parts->count + 1) * sizeof *names);
    for (size_t i = 0; i < parts->count; i++) {
        names[i] = catalog_row_name(scan, spans[i]);
    }
    text_set_build(scan->work.arena, names, parts->count, &scan->names);
    scan->seen = arena_allocate(scan->work.arena, scan->names.count + 1);
    memset(scan->seen, 0, scan->names.count + 1);
}

static void read_layout(struct catalog_scan *scan, struct catalog_entry *entry)
{
    const struct catalog_layout *layout = entry->row.layout.bytes == NULL ? NULL : catalog_layout_named(scan, entry->row.layout);
    if (layout == NULL) {
        return;
    }
    entry->layout_type = catalog_layout_type(scan->work.arena, layout);
    catalog_record_read(scan, entry);
    size_t before = scan->findings->count;
    catalog_fields_read(scan, layout, entry);
    if (scan->findings->count == before) {
        catalog_layout_measure(scan, entry);
        catalog_tail_check(scan, entry);
    }
}

static void read_entry(struct catalog_scan *scan, struct catalog_span span, size_t index)
{
    struct catalog_entry *entry = list_add(scan->work.arena, &scan->entries, sizeof *entry);
    size_t before = scan->findings->count;
    scan->current_index = index;
    scan->current = (struct text){"", 0};
    if (!catalog_is_group(&scan->source, span, "{")) {
        catalog_finding(scan, "descriptor-form", text_of(""), text_of("a row is not a braced list"));
        return;
    }
    catalog_row_read(scan, span, &entry->row);
    check_name(scan, entry);
    read_layout(scan, entry);
    catalog_ranges_check(scan, entry);
    if (scan->findings->count == before) {
        entry->hash = catalog_entry_hash(scan->work.arena, entry);
    }
}

static size_t descriptor_open(const struct catalog_source *source, size_t index)
{
    bool array = catalog_token_is(source, index, "catalog_entry") && catalog_token_kind_is(source, index + 1, CATALOG_NAME) &&
                 catalog_token_is(source, index + 2, "[");
    size_t close = array ? catalog_matching(source, index + 2) : 0;
    return array && catalog_token_is(source, close + 1, "=") && catalog_token_is(source, close + 2, "{") ? close + 2 : 0;
}

static size_t find_descriptor(struct catalog_scan *scan)
{
    const struct catalog_source *source = &scan->source;
    size_t found = 0;
    size_t count = 0;
    size_t place = 0;
    for (size_t i = 0; i + 2 < source->count; i++) {
        size_t open = descriptor_open(source, i);
        found = open > 0 ? open : found;
        place = open > 0 ? i : place;
        count += open > 0 ? 1 : 0;
    }
    if (count != 1) {
        catalog_finding(scan, count == 0 ? "descriptor-missing" : "descriptor-twice", text_of(""), text_of(""));
        return 0;
    }
    if (catalog_depth_at(source, place) != 0) {
        catalog_finding(scan, "descriptor-form", text_of(""), text_of("the descriptor is not at file scope"));
        return 0;
    }
    scan->descriptor = source->tokens[place + 1].text;
    return found;
}

static bool read_rows(struct catalog_scan *scan)
{
    size_t open = find_descriptor(scan);
    if (open == 0) {
        return false;
    }
    struct list parts = {NULL, 0, 0};
    catalog_split(scan, (struct catalog_span){open + 1, catalog_matching(&scan->source, open)}, ",", &parts);
    if (parts.count > CATALOG_INDEX_LIMIT) {
        catalog_finding(scan, "too-many-entries", text_of(""), text_of(""));
        return false;
    }
    const struct catalog_span *spans = parts.items;
    collect_names(scan, &parts);
    for (size_t i = 0; i < parts.count; i++) {
        read_entry(scan, spans[i], i);
    }
    scan->current_index = SIZE_MAX;
    scan->current = (struct text){"", 0};
    return true;
}

static struct json_value *chain_entries(struct catalog_scan *scan, struct text scope, bool whole, struct text *head)
{
    struct arena *arena = scan->work.arena;
    struct json_value *array = json_new(arena, JSON_ARRAY);
    struct catalog_entry *entries = scan->entries.items;
    struct text link = catalog_chain_start(arena, scope);
    for (size_t i = 0; i < scan->entries.count; i++) {
        whole = whole && entries[i].hash.length > 0;
        link = whole ? catalog_chain_next(arena, link, entries[i].hash) : (struct text){"", 0};
        entries[i].chain = link;
        json_append(arena, array, catalog_entry_json(arena, &entries[i], i));
    }
    *head = whole ? link : (struct text){"", 0};
    return array;
}

static struct json_value *text_or_null(struct arena *arena, struct text value)
{
    return value.length > 0 ? json_string(arena, value) : json_new(arena, JSON_NULL);
}

static struct json_value *scan_document(struct catalog_scan *scan, struct text scope, struct text bytes, bool whole)
{
    struct arena *arena = scan->work.arena;
    struct text head = {"", 0};
    struct json_value *entries = chain_entries(scan, scope, whole, &head);
    struct json_value *document = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, document, "schema", json_integer(arena, 2));
    json_put_literal(arena, document, "scope", json_string(arena, scope));
    json_put_literal(arena, document, "source_sha256", json_string(arena, sha256_text(arena, bytes)));
    json_put_literal(arena, document, "descriptor", text_or_null(arena, scan->descriptor));
    json_put_literal(arena, document, "length", json_integer(arena, (long long)scan->entries.count));
    json_put_literal(arena, document, "head", text_or_null(arena, head));
    json_put_literal(arena, document, "entries", entries);
    json_put_literal(arena, document, "findings", scan->findings);
    return document;
}

bool catalog_scan_text(struct work work, struct text scope, struct text bytes, struct json_value **document)
{
    struct catalog_scan scan;
    memset(&scan, 0, sizeof scan);
    scan.work = work;
    scan.findings = json_new(work.arena, JSON_ARRAY);
    scan.current_index = SIZE_MAX;
    if (!catalog_tokenize(work, bytes, &scan.source)) {
        return false;
    }
    catalog_layouts_find(&scan);
    catalog_types_check(&scan);
    bool clean = scan.findings->count == 0;
    bool whole = read_rows(&scan) && clean;
    *document = scan_document(&scan, scope, bytes, whole);
    return true;
}

static bool is_scope_form(struct text scope)
{
    bool good = scope.length > 0 && scope.length <= SCOPE_LIMIT;
    for (size_t i = 0; good && i < scope.length; i++) {
        good = scope.bytes[i] >= FIRST_VISIBLE && scope.bytes[i] <= LAST_VISIBLE;
    }
    return good;
}

static bool scan_file(struct work work, const struct option *options)
{
    struct text scope = text_of(option_string(&options[SCOPE]));
    struct text bytes;
    struct json_value *document = NULL;
    if (!is_scope_form(scope)) {
        return work_fail_literal(work, "UsageError", "catalog_scan: the scope is empty, too long, or not visible ASCII");
    }
    return file_read(work.arena, option_string(&options[INPUT]), &bytes, work.failure) && catalog_scan_text(work, scope, bytes, &document) &&
           tool_write_json(work, option_string(&options[OUTPUT]), document);
}

enum tool_exit catalog_scan_main(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    memcpy(options, option_table, sizeof option_table);
    struct argument_parser parser = {"catalog_scan", options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count, arguments) && scan_file(work, options);
    return done ? TOOL_DONE : tool_report(work.failure);
}
