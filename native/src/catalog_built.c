#include "catalog_run.h"

#include "directory.h"

enum { FAILED_KEYS = 3 };

static const char *const plan_modes[] = {"release", "san", "msan", "tsan", "android"};

static bool is_mode_name(const struct json_value *value)
{
    for (size_t i = 0; value != NULL && value->kind == JSON_STRING && i < sizeof plan_modes / sizeof plan_modes[0]; i++) {
        if (text_is(value->string, plan_modes[i])) {
            return true;
        }
    }
    return false;
}

static bool is_mode_list(const struct json_value *modes)
{
    bool shaped = modes != NULL && modes->kind == JSON_ARRAY && modes->count > 0;
    for (size_t i = 0; shaped && i < modes->count; i++) {
        shaped = is_mode_name(modes->items[i]);
    }
    return shaped && text_is(modes->items[0]->string, "release");
}

static bool is_failure(const struct json_value *failure)
{
    static const char *const keys[] = {"catalog", "mode", "message"};
    bool shaped = failure->kind == JSON_OBJECT && failure->count == FAILED_KEYS && is_mode_name(json_get_literal(failure, "mode"));
    for (size_t i = 0; shaped && i < sizeof keys / sizeof keys[0]; i++) {
        const struct json_value *value = json_get_literal(failure, keys[i]);
        shaped = value != NULL && value->kind == JSON_STRING;
    }
    return shaped;
}

static bool is_plan(const struct json_value *plan)
{
    const struct json_value *failed = json_get_literal(plan, "failed");
    bool shaped = plan->kind == JSON_OBJECT && plan->count == 2 && is_mode_list(json_get_literal(plan, "modes")) && failed != NULL &&
                  failed->kind == JSON_ARRAY;
    for (size_t i = 0; shaped && i < failed->count; i++) {
        shaped = is_failure(failed->items[i]);
    }
    return shaped;
}

bool catalog_plan_load(struct judge_context *context, struct catalog_run *run)
{
    const struct json_value *given = json_get_literal(context->manifest->inputs, "plan");
    const char *path = NULL;
    struct json_value *plan = NULL;
    if (given == NULL || given->kind == JSON_NULL) {
        return true;
    }
    if (!judge_path(context, "plan", &path) || !judge_read_json(context, path, &plan)) {
        return false;
    }
    run->plan = plan;
    return is_plan(plan) || judge_internal_error(context, text_of("catalog: the plan is not {modes: [release, ...], failed: [{catalog, mode, message}]}"));
}

static struct json_value *failure_of(const struct catalog_run *run, struct text name, struct text mode)
{
    const struct json_value *failed = json_get_literal(run->plan, "failed");
    for (size_t i = 0; i < failed->count; i++) {
        const struct json_value *failure = failed->items[i];
        if (text_equal(json_get_literal(failure, "catalog")->string, name) && text_equal(json_get_literal(failure, "mode")->string, mode)) {
            return json_get_literal(failure, "message");
        }
    }
    return json_new(run->context->arena, JSON_NULL);
}

static bool is_built_in(const struct catalog_run *run, struct text name, struct text mode)
{
    struct arena *arena = run->context->arena;
    const char *place = directory_join(arena, directory_join(arena, run->scans, name), mode);
    return directory_exists(place) && !path_is_link(place);
}

bool catalog_built(struct catalog_run *run, const struct catalog_item *item)
{
    struct arena *arena = run->context->arena;
    const struct json_value *modes = run->plan == NULL ? NULL : json_get_literal(run->plan, "modes");
    bool has_release = true;
    for (size_t i = 0; modes != NULL && i < modes->count; i++) {
        struct text mode = modes->items[i]->string;
        if (is_built_in(run, item->name, mode)) {
            continue;
        }
        struct json_value *finding = catalog_judge_finding(run, "catalog-not-built", SEVERITY_ERROR, item->name);
        json_put_literal(arena, finding, "mode", json_string(arena, mode));
        json_put_literal(arena, finding, "message", failure_of(run, item->name, mode));
        has_release = has_release && !text_is(mode, "release");
    }
    return has_release;
}
