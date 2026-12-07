#include "catalog.h"

#include "sha256.h"

#include <stdint.h>

static const char *const role_names[] = {"plain", "reserved", "part", "count"};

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

static void add_field_line(struct buffer *canonical, const char *word, const struct catalog_row *row)
{
    buffer_add_string(canonical, word);
    buffer_add_text(canonical, row->name);
    buffer_add_byte(canonical, ' ');
    buffer_add_string(canonical, catalog_scalar_name(row->scalar));
    if (row->count > 1) {
        buffer_add_byte(canonical, '[');
        buffer_add_unsigned(canonical, row->count);
        buffer_add_byte(canonical, ']');
    }
    buffer_add_byte(canonical, ' ');
    buffer_add_unsigned(canonical, row->offset);
    buffer_add_byte(canonical, ' ');
    buffer_add_unsigned(canonical, catalog_scalar_bytes(row->scalar) * row->count);
    buffer_add_byte(canonical, ' ');
    buffer_add_string(canonical, role_names[row->role]);
    buffer_add_byte(canonical, '\n');
}

static void add_tail_line(struct buffer *canonical, const struct catalog_entry *entry)
{
    static const char *const tail_names[] = {"tail none", "tail text ", "tail records "};
    buffer_add_string(canonical, tail_names[entry->tail]);
    if (entry->tail != TAIL_NONE) {
        buffer_add_unsigned(canonical, entry->tail_max);
    }
    if (entry->tail == TAIL_RECORDS) {
        buffer_add_byte(canonical, ' ');
        buffer_add_unsigned(canonical, entry->record_bytes);
    }
    buffer_add_byte(canonical, '\n');
}

struct text catalog_entry_hash(struct arena *arena, const struct catalog_entry *entry)
{
    struct buffer canonical;
    buffer_start(&canonical, arena);
    buffer_add_string(&canonical, "entry ");
    buffer_add_text(&canonical, entry->name);
    buffer_add_byte(&canonical, '\n');
    for (size_t i = 0; i < entry->fixed.count; i++) {
        add_field_line(&canonical, "field ", &entry->fixed.rows[i]);
    }
    add_tail_line(&canonical, entry);
    for (size_t i = 0; entry->tail == TAIL_RECORDS && i < entry->record.count; i++) {
        add_field_line(&canonical, "record ", &entry->record.rows[i]);
    }
    return sha256_text(arena, buffer_text(&canonical));
}

static void add_ranges(struct arena *arena, struct json_value *ranges, const struct catalog_part *part, const char *word)
{
    for (size_t i = 0; i < part->count; i++) {
        const struct catalog_row *row = &part->rows[i];
        if (!row->bounded) {
            continue;
        }
        struct json_value *range = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, range, "part", json_literal(arena, word));
        json_put_literal(arena, range, "field", json_string(arena, row->name));
        json_put_literal(arena, range, "low", json_string(arena, catalog_number_text(arena, row->low)));
        json_put_literal(arena, range, "high", json_string(arena, catalog_number_text(arena, row->high)));
        json_append(arena, ranges, range);
    }
}

static void add_kind_facts(struct arena *arena, struct json_value *object, const struct catalog_entry *entry, bool known)
{
    static const char *const border_names[] = {"", "internal", "external"};
    static const char *const use_names[] = {"", "consumed", "recorded-only"};
    json_put_literal(arena, object, "border", known ? json_literal(arena, border_names[entry->border]) : json_new(arena, JSON_NULL));
    json_put_literal(arena, object, "use", known ? json_literal(arena, use_names[entry->use]) : json_new(arena, JSON_NULL));
    json_put_literal(arena, object, "tail_max_bytes", known ? json_integer(arena, (long long)entry->tail_max) : json_new(arena, JSON_NULL));
}

static void add_layout_facts(struct arena *arena, struct json_value *object, const struct catalog_entry *entry, bool known)
{
    static const char *const tail_names[] = {"none", "text", "records"};
    bool shaped = known && entry->fixed.shape != NULL;
    json_put_literal(arena, object, "object", text_or_null(arena, known ? entry->object->name : text_of("")));
    json_put_literal(arena, object, "layout", text_or_null(arena, shaped ? entry->fixed.shape->type : text_of("")));
    json_put_literal(arena, object, "fixed_bytes", known ? json_integer(arena, (long long)entry->fixed_bytes) : json_new(arena, JSON_NULL));
    json_put_literal(arena, object, "tail", known ? json_literal(arena, tail_names[entry->tail]) : json_new(arena, JSON_NULL));
}

static struct json_value *entry_json(struct arena *arena, const struct catalog_entry *entry, size_t index, struct text chain)
{
    struct json_value *object = json_new(arena, JSON_OBJECT);
    struct json_value *ranges = json_new(arena, JSON_ARRAY);
    bool known = entry != NULL && entry->clean;
    if (known) {
        add_ranges(arena, ranges, &entry->fixed, "field");
    }
    if (known && entry->tail == TAIL_RECORDS) {
        add_ranges(arena, ranges, &entry->record, "record");
    }
    json_put_literal(arena, object, "index", json_integer(arena, (long long)index));
    json_put_literal(arena, object, "name", text_or_null(arena, entry == NULL ? text_of("") : entry->name));
    json_put_literal(arena, object, "hash", text_or_null(arena, known ? entry->hash : text_of("")));
    json_put_literal(arena, object, "chain", text_or_null(arena, chain));
    json_put_literal(arena, object, "ranges", ranges);
    add_layout_facts(arena, object, entry, known);
    add_kind_facts(arena, object, entry, known);
    return object;
}

static struct json_value *entries_json(struct catalog_scan *scan, struct text *head)
{
    struct arena *arena = scan->work.arena;
    struct json_value *array = json_new(arena, JSON_ARRAY);
    const struct catalog_book *book = scan->book;
    struct text link = catalog_chain_start(arena, book->name);
    bool whole = true;
    for (size_t i = 0; i < book->count; i++) {
        const struct catalog_entry *entry = book->entries[i];
        whole = whole && entry != NULL && entry->clean;
        link = whole ? catalog_chain_next(arena, link, entry->hash) : (struct text){"", 0};
        json_append(arena, array, entry_json(arena, entry, i, link));
    }
    *head = whole && scan->findings->count == 0 ? link : (struct text){"", 0};
    return array;
}

struct json_value *catalog_document(struct catalog_scan *scan, struct text name)
{
    struct arena *arena = scan->work.arena;
    struct text head = {"", 0};
    bool read = scan->book != NULL;
    struct json_value *entries = read ? entries_json(scan, &head) : json_new(arena, JSON_ARRAY);
    struct json_value *document = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, document, "schema", json_integer(arena, CATALOG_SCAN_SCHEMA));
    json_put_literal(arena, document, "name", json_string(arena, name));
    json_put_literal(arena, document, "scope", read ? json_integer(arena, (long long)scan->book->scope) : json_new(arena, JSON_NULL));
    json_put_literal(arena, document, "length", json_integer(arena, read ? (long long)scan->book->count : 0));
    json_put_literal(arena, document, "head", text_or_null(arena, head));
    json_put_literal(arena, document, "entries", entries);
    json_put_literal(arena, document, "findings", scan->findings);
    return document;
}
