#include "catalog_lock.h"

#include "buffer.h"
#include "catalog_chain.h"

enum { SCAN_SCHEMA_FIRST = 4, SCAN_SCHEMA_LAST = 5, LIBRARY_SCOPE = 16, SCOPE_LIMIT = 65535 };

static bool refuse(struct text *problem, const char *why)
{
    *problem = text_of(why);
    return false;
}

static bool string_of(const struct json_value *object, const char *key, struct text *value)
{
    const struct json_value *found = json_get_literal(object, key);
    if (found == NULL || found->kind != JSON_STRING) {
        return false;
    }
    *value = found->string;
    return true;
}

static bool read_range(const struct json_value *item, struct catalog_lock_range *range)
{
    struct text part = {"", 0};
    bool read = item->kind == JSON_OBJECT && string_of(item, "part", &part) && string_of(item, "field", &range->field) &&
                string_of(item, "low", &range->low) && string_of(item, "high", &range->high);
    range->record = text_is(part, "record");
    return read && (range->record || text_is(part, "field")) && catalog_is_name(range->field) && catalog_is_signed(range->low) &&
           catalog_is_signed(range->high);
}

static bool read_ranges(struct arena *arena, const struct json_value *entry, struct catalog_lock_entry *item)
{
    const struct json_value *ranges = json_get_literal(entry, "ranges");
    if (ranges == NULL || ranges->kind != JSON_ARRAY) {
        return false;
    }
    item->ranges = arena_allocate(arena, (ranges->count + 1) * sizeof *item->ranges);
    for (size_t i = 0; i < ranges->count; i++) {
        if (!read_range(ranges->items[i], &item->ranges[i])) {
            return false;
        }
        item->range_count++;
    }
    return true;
}

static bool read_entries(struct arena *arena, const struct json_value *entries, struct catalog_lock *lock)
{
    for (size_t i = 0; i < entries->count; i++) {
        const struct json_value *entry = entries->items[i];
        struct catalog_lock_entry *item = &lock->entries[i];
        *item = (struct catalog_lock_entry){{NULL, 0}, {NULL, 0}, NULL, 0};
        bool read = entry->kind == JSON_OBJECT && json_number_equals(json_get_literal(entry, "index"), (long long)i) &&
                    string_of(entry, "name", &item->name) && string_of(entry, "hash", &item->hash);
        if (!read || !catalog_is_name(item->name) || !catalog_is_digest(item->hash) || !read_ranges(arena, entry, item)) {
            return false;
        }
        lock->count++;
    }
    return true;
}

static bool read_scope(struct arena *arena, const struct json_value *scan, struct catalog_lock *lock)
{
    const struct json_value *scope = json_get_literal(scan, "scope");
    if (scope == NULL || !json_is_integer(scope) || scope->integer < 0 || scope->integer > SCOPE_LIMIT) {
        return false;
    }
    struct buffer word;
    buffer_start(&word, arena);
    if (scope->integer == LIBRARY_SCOPE) {
        buffer_add_string(&word, "library");
    } else {
        buffer_add_unsigned(&word, (unsigned long long)scope->integer);
    }
    lock->scope = buffer_text(&word);
    return true;
}

static bool is_clean(const struct json_value *scan)
{
    const struct json_value *findings = json_get_literal(scan, "findings");
    return findings != NULL && findings->kind == JSON_ARRAY && findings->count == 0;
}

static bool is_scan_schema(const struct json_value *schema)
{
    return json_number_equals(schema, SCAN_SCHEMA_FIRST) || json_number_equals(schema, SCAN_SCHEMA_LAST);
}

static bool is_scan(const struct json_value *scan, const struct json_value *entries, struct catalog_lock *lock)
{
    return is_scan_schema(json_get_literal(scan, "schema")) && entries != NULL && entries->kind == JSON_ARRAY &&
           string_of(scan, "name", &lock->name) && catalog_is_name(lock->name);
}

bool catalog_lock_of_scan(struct arena *arena, const struct json_value *scan, struct catalog_lock *lock, struct text *problem)
{
    const struct json_value *entries = scan == NULL ? NULL : json_get_literal(scan, "entries");
    *lock = (struct catalog_lock){{NULL, 0}, {NULL, 0}, NULL, 0, {NULL, 0}};
    if (!is_scan(scan, entries, lock)) {
        return refuse(problem, "not a catalog scan");
    }
    if (!is_clean(scan) || !string_of(scan, "head", &lock->head)) {
        return refuse(problem, "the scan has findings: a catalog with findings has no lock");
    }
    lock->entries = arena_allocate(arena, (entries->count + 1) * sizeof *lock->entries);
    bool read = read_scope(arena, scan, lock) && read_entries(arena, entries, lock);
    if (!read || !text_equal(lock->head, catalog_lock_chain(arena, lock, lock->count))) {
        return refuse(problem, "not a catalog scan");
    }
    return true;
}
