#include "catalog_judge.h"

#include "catalog_run.h"
#include "directory.h"

static bool is_name_of_list(const struct catalog_list *list, struct text name)
{
    for (size_t i = 0; i < list->count; i++) {
        if (text_equal(list->items[i].name, name)) {
            return true;
        }
    }
    return false;
}

bool catalog_removed(struct catalog_run *run)
{
    struct arena *arena = run->context->arena;
    for (size_t i = 0; i < run->base_locks->count; i++) {
        const struct json_value *lock = run->base_locks->items[i];
        struct text name = json_get_literal(lock, "name")->string;
        if (is_name_of_list(&run->list, name)) {
            continue;
        }
        bool approved = approvals_covering(&run->approvals, "catalog-removal", name) != NULL;
        struct json_value *finding = catalog_judge_finding(run, "catalog-removed", approved ? SEVERITY_INFO : SEVERITY_ERROR, name);
        json_put_literal(arena, finding, "lock", json_string(arena, json_get_literal(lock, "path")->string));
    }
    return true;
}

static bool judge_item(struct catalog_run *run, const struct catalog_item *item)
{
    struct catalog_sides sides;
    bool trusted = false;
    if (!catalog_built(run, item)) {
        return true;
    }
    if (!catalog_read_scan(run, item, &sides) || !catalog_read_locks(run, &sides)) {
        return false;
    }
    catalog_scan_findings(run, &sides);
    return catalog_confirmed(run, &sides, &trusted) && catalog_compare(run, &sides, trusted);
}

static bool is_base_lock(const struct json_value *lock)
{
    static const char *const keys[] = {"name", "path", "text"};
    bool shaped = lock->kind == JSON_OBJECT && lock->count == sizeof keys / sizeof keys[0];
    for (size_t i = 0; shaped && i < sizeof keys / sizeof keys[0]; i++) {
        const struct json_value *value = json_get_literal(lock, keys[i]);
        shaped = value != NULL && value->kind == JSON_STRING;
    }
    return shaped;
}

static bool load_approvals(struct judge_context *context, struct catalog_run *run)
{
    const struct json_value *given = json_get_literal(context->manifest->inputs, "approvals");
    const char *path = NULL;
    if (given == NULL || given->kind == JSON_NULL) {
        return true;
    }
    return judge_path(context, "approvals", &path) && approvals_load_resolved(context, path, &run->approvals);
}

static bool load_base(struct judge_context *context, struct catalog_run *run)
{
    const char *locks_path = NULL;
    struct json_value *locks = NULL;
    if (!judge_path(context, "base_locks", &locks_path) || !judge_read_json(context, locks_path, &locks)) {
        return false;
    }
    run->base_locks = json_get_literal(locks, "locks");
    bool shaped = json_number_equals(json_get_literal(locks, "schema"), 2) && run->base_locks != NULL && run->base_locks->kind == JSON_ARRAY;
    for (size_t i = 0; shaped && i < run->base_locks->count; i++) {
        shaped = is_base_lock(run->base_locks->items[i]);
    }
    return (shaped || judge_internal_error(context, text_of("catalog: base_locks is not {schema 2, locks: [{name, path, text}]}"))) &&
           load_approvals(context, run) && catalog_plan_load(context, run);
}

static bool load_structures(struct judge_context *context, struct catalog_run *run)
{
    const struct json_value *given = json_get_literal(context->manifest->inputs, "structure");
    const char *path = NULL;
    struct directory_listing listing;
    bool listed = run->list.count > 0;
    if (given == NULL || given->kind == JSON_NULL) {
        return !listed || judge_internal_error(context, text_of("catalog: structure is null, but catalogs.toml lists a catalog"));
    }
    if (!judge_path(context, "structure", &path)) {
        return false;
    }
    if (!directory_exists(path)) {
        return judge_internal_error(context, text_of("catalog: structure names no directory"));
    }
    if (!directory_list(context->arena, path, &listing, context->failure)) {
        return false;
    }
    if (listing.count == 0) {
        return !listed || judge_internal_error(context, text_of("catalog: structure is empty, but catalogs.toml lists a catalog"));
    }
    return structure_load_directory(context->arena, path, &run->structures, context->failure);
}

static bool load_run(struct judge_context *context, struct catalog_run *run)
{
    const char *list_path = NULL;
    const char *facts_path = NULL;
    *run = (struct catalog_run){.context = context};
    if (!judge_path(context, "catalogs", &list_path) || !catalog_list_read(context, list_path, &run->list) ||
        !judge_path(context, "scans", &run->scans) || !judge_path(context, "tree", &run->tree) ||
        !judge_path(context, "gitfacts", &facts_path) || !gitfacts_load(context->arena, facts_path, &run->facts, context->failure)) {
        return false;
    }
    if (!load_structures(context, run)) {
        return false;
    }
    run->test_only = catalog_test_only(context->arena, &run->structures);
    return load_base(context, run);
}

bool catalog_judge(struct judge_context *context)
{
    const struct json_value *catalogs = json_get_literal(context->manifest->inputs, "catalogs");
    struct catalog_run run;
    if (catalogs == NULL || catalogs->kind != JSON_STRING) {
        judge_finding(context, "not-applicable", SEVERITY_INFO);
        return true;
    }
    if (!load_run(context, &run)) {
        return false;
    }
    for (size_t i = 0; i < run.list.count; i++) {
        if (!judge_item(&run, &run.list.items[i])) {
            return false;
        }
    }
    json_put_literal(context->arena, context->result->metadata, "catalogs", json_integer(context->arena, (long long)run.list.count));
    return catalog_unlisted(&run) && catalog_casts(&run) && catalog_removed(&run);
}
