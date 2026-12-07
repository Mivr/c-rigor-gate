#include "catalog_judge.h"

#include "catalog_run.h"

static bool is_lock_of_list(const struct catalog_list *list, struct text path)
{
    for (size_t i = 0; i < list->count; i++) {
        if (text_equal(list->items[i].lock, path)) {
            return true;
        }
    }
    return false;
}

bool catalog_removed(struct catalog_run *run)
{
    struct arena *arena = run->context->arena;
    for (size_t i = 0; i < run->base_locks->count; i++) {
        const struct json_member *member = &run->base_locks->members[i];
        if (member->value->kind != JSON_NULL && member->value->kind != JSON_STRING) {
            return catalog_refuse(run->context, "a merge-base lock is not a text or null: ", member->key);
        }
        if (member->value->kind == JSON_STRING && !is_lock_of_list(&run->list, member->key)) {
            struct json_value *finding = judge_finding(run->context, "catalog-removed", SEVERITY_INFO);
            json_put_literal(arena, finding, "lock", json_string(arena, member->key));
        }
    }
    return true;
}

static bool judge_item(struct catalog_run *run, const struct catalog_item *item)
{
    struct catalog_sides sides;
    bool trusted = false;
    if (!catalog_read_scan(run, item, &sides) || !catalog_read_locks(run, &sides) || !catalog_read_base_scan(run, &sides)) {
        return false;
    }
    catalog_scan_findings(run, &sides);
    return catalog_confirmed(run, &sides, &trusted) && catalog_compare(run, &sides, trusted);
}

static bool load_base(struct judge_context *context, struct catalog_run *run)
{
    const char *locks_path = NULL;
    struct json_value *locks = NULL;
    if (!judge_path(context, "base_locks", &locks_path) || !judge_read_json(context, locks_path, &locks) ||
        !judge_path(context, "base_scans", &run->base_scans)) {
        return false;
    }
    run->base_locks = json_get_literal(locks, "locks");
    if (!json_number_equals(json_get_literal(locks, "schema"), 1) || run->base_locks == NULL || run->base_locks->kind != JSON_OBJECT) {
        return judge_internal_error(context, text_of("catalog: base_locks is not {schema 1, locks}"));
    }
    return true;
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
    return catalog_unlisted(&run) && catalog_removed(&run);
}
