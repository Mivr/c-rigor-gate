#include "catalog_run.h"

#include "catalog_chain.h"
#include "directory.h"

enum { SCAN_SCHEMA = 2 };

struct json_value *catalog_judge_finding(struct catalog_run *run, const char *rule, enum severity severity, struct text scope)
{
    struct json_value *finding = judge_finding(run->context, rule, severity);
    json_put_literal(run->context->arena, finding, "catalog", json_string(run->context->arena, scope));
    return finding;
}

bool catalog_read_side(struct catalog_run *run, const struct catalog_item *item, const char *name, struct json_value **document)
{
    struct arena *arena = run->context->arena;
    const char *path = directory_join(arena, directory_join(arena, run->scans, item->scope), text_of(name));
    return judge_read_json(run->context, path, document);
}

static bool is_list_of_objects(const struct json_value *value)
{
    for (size_t i = 0; value != NULL && value->kind == JSON_ARRAY && i < value->count; i++) {
        if (value->items[i]->kind != JSON_OBJECT) {
            return false;
        }
    }
    return value != NULL && value->kind == JSON_ARRAY;
}

static size_t hashed_count(const struct json_value *entries)
{
    size_t count = 0;
    while (count < entries->count) {
        const struct json_value *hash = json_get_literal(entries->items[count], "hash");
        if (hash == NULL || hash->kind != JSON_STRING || !catalog_is_digest(hash->string)) {
            break;
        }
        count++;
    }
    return count;
}

bool catalog_read_scan(struct catalog_run *run, const struct catalog_item *item, struct catalog_sides *sides)
{
    struct json_value *scan = NULL;
    *sides = (struct catalog_sides){.item = item};
    if (!catalog_read_side(run, item, "release/scan.json", &scan)) {
        return false;
    }
    const struct json_value *scope = json_get_literal(scan, "scope");
    const struct json_value *entries = json_get_literal(scan, "entries");
    const struct json_value *findings = json_get_literal(scan, "findings");
    bool shaped = scan->kind == JSON_OBJECT && json_number_equals(json_get_literal(scan, "schema"), SCAN_SCHEMA) && scope != NULL &&
                  scope->kind == JSON_STRING && text_equal(scope->string, item->scope);
    if (!shaped || !is_list_of_objects(entries) || !is_list_of_objects(findings)) {
        return catalog_refuse(run->context, "not the catalog scan of ", item->scope);
    }
    sides->scan = scan;
    sides->hashed = hashed_count(entries);
    sides->scan_clean = findings->count == 0 && sides->hashed == entries->count;
    return true;
}

static struct json_value *or_null(struct arena *arena, struct json_value *value)
{
    return value == NULL ? json_new(arena, JSON_NULL) : value;
}

static void copy_key(struct catalog_run *run, struct json_value *finding, const struct json_value *from, const char *key)
{
    json_put_literal(run->context->arena, finding, key, or_null(run->context->arena, json_get_literal(from, key)));
}

void catalog_scan_findings(struct catalog_run *run, const struct catalog_sides *sides)
{
    static const char *const copied[] = {"index", "entry", "field", "detail"};
    const struct json_value *findings = json_get_literal(sides->scan, "findings");
    for (size_t i = 0; i < findings->count; i++) {
        struct json_value *finding = catalog_judge_finding(run, "entry-layout-rule", SEVERITY_ERROR, sides->item->scope);
        json_put_literal(run->context->arena, finding, "layout_rule", or_null(run->context->arena, json_get_literal(findings->items[i], "rule")));
        for (size_t key = 0; key < sizeof copied / sizeof copied[0]; key++) {
            copy_key(run, finding, findings->items[i], copied[key]);
        }
    }
}
