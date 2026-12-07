#include "catalog_run.h"

#include "directory.h"

enum { BASE_SCAN_SCHEMA = 5 };

static bool is_word_of(const struct json_value *value, const char *first, const char *second)
{
    return value != NULL && value->kind == JSON_STRING && (text_is(value->string, first) || text_is(value->string, second));
}

static bool is_string_equal(const struct json_value *value, struct text expected)
{
    return value != NULL && value->kind == JSON_STRING && text_equal(value->string, expected);
}

static bool base_entry_fits(const struct json_value *entry, const struct catalog_lock_entry *locked)
{
    return entry->kind == JSON_OBJECT && is_string_equal(json_get_literal(entry, "name"), locked->name) &&
           is_word_of(json_get_literal(entry, "border"), "internal", "external") &&
           is_word_of(json_get_literal(entry, "use"), "consumed", "recorded-only");
}

static bool base_scan_fits(const struct json_value *scan, const struct catalog_sides *sides)
{
    const struct json_value *entries = scan->kind == JSON_OBJECT ? json_get_literal(scan, "entries") : NULL;
    bool fits = entries != NULL && json_number_equals(json_get_literal(scan, "schema"), BASE_SCAN_SCHEMA) &&
                is_string_equal(json_get_literal(scan, "name"), sides->item->name) && entries->kind == JSON_ARRAY &&
                entries->count >= sides->base.count;
    for (size_t i = 0; fits && i < sides->base.count; i++) {
        fits = base_entry_fits(entries->items[i], &sides->base.entries[i]);
    }
    return fits;
}

bool catalog_read_base_scan(struct catalog_run *run, struct catalog_sides *sides)
{
    struct arena *arena = run->context->arena;
    struct json_value *scan = NULL;
    if (!sides->has_base) {
        return true;
    }
    const char *path = directory_join(arena, directory_join(arena, run->base_scans, sides->item->name), text_of("scan.json"));
    if (!judge_read_json(run->context, path, &scan)) {
        return false;
    }
    if (!base_scan_fits(scan, sides)) {
        return catalog_refuse(run->context, "not the merge-base scan of the lock of ", sides->item->name);
    }
    sides->base_entries = json_get_literal(scan, "entries");
    return true;
}
