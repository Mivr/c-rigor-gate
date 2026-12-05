#include "catalog_lock.h"

#include "catalog_chain.h"

enum { SCAN_SCHEMA = 2 };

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

static bool read_entries(const struct json_value *entries, struct catalog_lock *lock)
{
    for (size_t i = 0; i < entries->count; i++) {
        const struct json_value *entry = entries->items[i];
        struct catalog_lock_entry *item = &lock->entries[i];
        bool read = entry->kind == JSON_OBJECT && json_number_equals(json_get_literal(entry, "index"), (long long)i) &&
                    string_of(entry, "name", &item->name) && string_of(entry, "hash", &item->hash);
        if (!read || !catalog_is_word(item->name) || !catalog_is_digest(item->hash)) {
            return false;
        }
        lock->count++;
    }
    return true;
}

static bool is_clean(const struct json_value *scan)
{
    const struct json_value *findings = json_get_literal(scan, "findings");
    return json_number_equals(json_get_literal(scan, "schema"), SCAN_SCHEMA) && findings != NULL && findings->kind == JSON_ARRAY &&
           findings->count == 0;
}

bool catalog_lock_of_scan(struct arena *arena, const struct json_value *scan, struct catalog_lock *lock, struct text *problem)
{
    const struct json_value *entries = scan == NULL ? NULL : json_get_literal(scan, "entries");
    *lock = (struct catalog_lock){{NULL, 0}, NULL, 0, {NULL, 0}};
    if (entries == NULL || entries->kind != JSON_ARRAY || !string_of(scan, "scope", &lock->scope) || !catalog_is_word(lock->scope)) {
        return refuse(problem, "not a catalog scan");
    }
    if (!is_clean(scan) || !string_of(scan, "head", &lock->head)) {
        return refuse(problem, "the scan has findings: a catalog with findings has no lock");
    }
    lock->entries = arena_allocate(arena, (entries->count + 1) * sizeof *lock->entries);
    if (!read_entries(entries, lock) || !text_equal(lock->head, catalog_lock_chain(arena, lock, lock->count))) {
        return refuse(problem, "not a catalog scan");
    }
    return true;
}
