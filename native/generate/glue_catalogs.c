#include "glue_catalogs.h"

#include "c_names.h"
#include "file_io.h"
#include "glue_words.h"
#include "json_read.h"

enum { SCAN_SCHEMA_FIRST = 4, SCAN_SCHEMA_LAST = 5 };
enum { LAST_SUBSYSTEM_SCOPE = 5, FOREIGN_SCOPE = 15, LIBRARY_SCOPE = 16, MAX_INDEX = 65535, MAX_FIXED_BYTES = 256 };

struct catalog_read {
    struct glue_module *module;
    struct text path;
    bool has_kind;
    long long scope;
};

static bool refuse_scan(const struct catalog_read *read, const char *why)
{
    return glue_refuse(read->module, "catalog scan", read->path, why);
}

static bool integer_in(const struct json_value *value, long long low, long long high)
{
    return value != NULL && value->kind == JSON_INTEGER && value->integer >= low && value->integer <= high;
}

static bool identifier_in(const struct json_value *entry, const char *key, struct text *out)
{
    const struct json_value *value = json_get_literal(entry, key);
    if (value == NULL || value->kind != JSON_STRING || !c_name_is_identifier(value->string) || c_name_is_keyword(value->string)) {
        return false;
    }
    *out = value->string;
    return true;
}

static bool layout_in(const struct json_value *entry, struct text *out)
{
    static const char tag[] = "struct ";
    const struct json_value *value = json_get_literal(entry, "layout");
    if (value == NULL || value->kind != JSON_STRING) {
        return false;
    }
    struct text name = value->string;
    if (text_starts_with(name, text_of(tag))) {
        name = (struct text){name.bytes + sizeof tag - 1, name.length - (sizeof tag - 1)};
    }
    *out = value->string;
    return c_name_is_identifier(name) && !c_name_is_keyword(name);
}

static bool tail_in(const struct json_value *entry, enum glue_tail *tail)
{
    const struct json_value *value = json_get_literal(entry, "tail");
    static const char *const forms[] = {"none", "text", "records"};
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        if (json_is_string(value, forms[i])) {
            *tail = (enum glue_tail)i;
            return true;
        }
    }
    return false;
}

static bool entry_of(const struct catalog_read *read, const struct json_value *item, struct glue_entry *entry)
{
    const struct json_value *name = json_get_literal(item, "name");
    const struct json_value *index = json_get_literal(item, "index");
    const struct json_value *fixed = json_get_literal(item, "fixed_bytes");
    if (name == NULL || name->kind != JSON_STRING || !glue_is_dotted(name->string) || !integer_in(index, 0, MAX_INDEX) ||
        !integer_in(fixed, 1, MAX_FIXED_BYTES)) {
        return refuse_scan(read, "has an entry without a dotted name, an index or a fixed size");
    }
    if (!identifier_in(item, "object", &entry->object) || !layout_in(item, &entry->layout) || !tail_in(item, &entry->tail)) {
        return refuse_scan(read, "has an entry without its object, layout or tail form");
    }
    *entry = (struct glue_entry){name->string, entry->object, entry->layout, fixed->integer, entry->tail, read->has_kind, read->scope, index->integer};
    return true;
}

static bool same_entry(const struct glue_entry *left, const struct glue_entry *right)
{
    return text_equal(left->object, right->object) && text_equal(left->layout, right->layout) && left->fixed_bytes == right->fixed_bytes &&
           left->tail == right->tail;
}

static bool merge_kind(const struct catalog_read *read, struct glue_entry *known, const struct glue_entry *entry)
{
    if (!same_entry(known, entry)) {
        return glue_refuse(read->module, "entry", entry->name, "is written differently in two catalog scans");
    }
    if (known->has_kind && entry->has_kind && (known->scope != entry->scope || known->index != entry->index)) {
        return glue_refuse(read->module, "entry", entry->name, "has two kinds in the catalog scans");
    }
    if (entry->has_kind) {
        *known = *entry;
    }
    return true;
}

static bool add_entry(const struct catalog_read *read, const struct json_value *item)
{
    struct glue_entry entry = {0};
    if (!entry_of(read, item, &entry)) {
        return false;
    }
    struct glue_entry *entries = read->module->entries.items;
    for (size_t i = 0; i < read->module->entries.count; i++) {
        if (text_equal(entries[i].name, entry.name)) {
            return merge_kind(read, &entries[i], &entry);
        }
    }
    struct glue_entry *added = list_add(read->module->work.arena, &read->module->entries, sizeof *added);
    *added = entry;
    return true;
}

static bool scans_clean(const struct json_value *root)
{
    const struct json_value *findings = json_get_literal(root, "findings");
    const struct json_value *head = json_get_literal(root, "head");
    bool none = findings != NULL && findings->kind == JSON_ARRAY && findings->count == 0;
    return none && head != NULL && head->kind == JSON_STRING;
}

static bool header_of(struct catalog_read *read, const struct json_value *root)
{
    const struct json_value *scope = json_get_literal(root, "scope");
    if (!integer_in(json_get_literal(root, "schema"), SCAN_SCHEMA_FIRST, SCAN_SCHEMA_LAST)) {
        return refuse_scan(read, "is not a catalog scan of schema 4 or 5");
    }
    if (!scans_clean(root)) {
        return refuse_scan(read, "has findings: the catalog does not scan");
    }
    bool kinds = integer_in(scope, 0, LAST_SUBSYSTEM_SCOPE) || integer_in(scope, FOREIGN_SCOPE, FOREIGN_SCOPE);
    if (!kinds && !integer_in(scope, LIBRARY_SCOPE, LIBRARY_SCOPE)) {
        return refuse_scan(read, "has a scope other than 0 to 5, 15 or 16 (a catalog of scope 14 would take the kinds of the slots)");
    }
    read->has_kind = kinds;
    read->scope = scope->integer;
    return true;
}

bool glue_catalogs_read(struct glue_module *module, const char *path)
{
    struct catalog_read read = {.module = module, .path = text_of(path)};
    struct text contents;
    struct json_value *root = NULL;
    if (!file_read(module->work.arena, path, &contents, module->work.failure) ||
        !json_parse(module->work.arena, contents, &root, module->work.failure) || !header_of(&read, root)) {
        return false;
    }
    const struct json_value *entries = json_get_literal(root, "entries");
    if (entries == NULL || entries->kind != JSON_ARRAY) {
        return refuse_scan(&read, "has no list of entries");
    }
    for (size_t i = 0; i < entries->count; i++) {
        if (!add_entry(&read, entries->items[i])) {
            return false;
        }
    }
    return true;
}

const struct glue_entry *glue_catalogs_find(const struct glue_module *module, struct text name)
{
    const struct glue_entry *entries = module->entries.items;
    for (size_t i = 0; i < module->entries.count; i++) {
        if (text_equal(entries[i].name, name)) {
            return &entries[i];
        }
    }
    return NULL;
}
