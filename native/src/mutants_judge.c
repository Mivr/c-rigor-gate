#include "mutants_judge.h"

#include "grade_policy.h"
#include "mutants_gate.h"
#include "perf_targets_judge.h"
#include "pycheck.h"
#include "role_judge.h"

#include <string.h>

enum mutants_frames { TASK_FRAMES = 2, TARGET_FRAMES = 6, BUNDLE_FRAMES = 4, LISTED_FRAMES = 2 };

struct label_filter label_filter_of(struct arena *arena, const struct json_value *container)
{
    struct label_filter filter = {container, {NULL, 0}};
    size_t capacity = container->kind == JSON_ARRAY ? container->count : 0;
    struct text *strings = arena_allocate(arena, (capacity + 1) * sizeof *strings);
    size_t count = 0;
    for (size_t i = 0; i < capacity; i++) {
        if (container->items[i]->kind == JSON_STRING) {
            strings[count++] = container->items[i]->string;
        }
    }
    text_set_build(arena, strings, count, &filter.strings);
    return filter;
}

bool label_filter_has(struct pyaccess access, const struct label_filter *filter, struct text label, bool *found)
{
    if (filter->container->kind != JSON_ARRAY) {
        return pycheck_contains_text(access, filter->container, label, found);
    }
    *found = text_set_has(&filter->strings, label);
    return true;
}

bool mutants_open_plan(struct judge_context *context, struct module_plan *plan)
{
    const char *path = NULL;
    struct json_value *document = NULL;
    memset(plan, 0, sizeof *plan);
    plan->context = context;
    plan->tier_keys = json_new(context->arena, JSON_ARRAY);
    if (!judge_path(context, "plan", &path) || !judge_read_json(context, path, &document)) {
        return false;
    }
    plan->document = document;
    return true;
}

bool mutants_plan_layout(struct module_plan *plan, struct layout *layout)
{
    struct json_value *document = NULL;
    return pyaccess_key(judge_access(plan->context), plan->document, "layout", &document) &&
           mutants_plan_layout_of(judge_access(plan->context), document, layout);
}

bool mutants_listed(struct judge_context *context, size_t extra_frames, struct text_set *listed)
{
    struct grade_policy_source source = {NULL, extra_frames};
    struct json_value *document = NULL;
    return judge_path(context, "policy", &source.path) && grade_policy_load(context, source, &document) &&
           grade_policy_labels(context, document, listed);
}

struct json_value *mutants_target_map(struct arena *arena, const struct planned_modules *modules)
{
    struct json_value *targets = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < modules->count; i++) {
        json_put(arena, targets, modules->items[i].label, json_string(arena, modules->items[i].target));
    }
    return targets;
}

static bool head_plan(struct module_plan *plan)
{
    struct perf_frames frames = {TARGET_FRAMES, BUNDLE_FRAMES};
    struct perf_bundle bundle;
    struct perf_targets targets;
    struct layout layout;
    struct text_set listed;
    struct plan_inputs inputs = {&layout, &listed, &targets};
    return perf_targets_of(plan->context, frames, &bundle, &targets) && mutants_plan_layout(plan, &layout) &&
           mutants_listed(plan->context, LISTED_FRAMES, &listed) && mutants_choose(plan->context, &inputs, &plan->modules);
}

bool mutants_planned(struct judge_context *context, struct planned_modules *modules)
{
    struct module_plan plan;
    bool planned = mutants_open_plan(context, &plan) && head_plan(&plan);
    *modules = plan.modules;
    return planned;
}

static void put_empty(struct module_plan *plan, const char *key, enum json_kind kind)
{
    json_set_literal(plan->context->arena, plan->context->result->metadata, key, json_new(plan->context->arena, kind));
}

static bool judge_built(struct module_plan *plan)
{
    struct arena *arena = plan->context->arena;
    struct json_value *metadata = plan->context->result->metadata;
    struct json_value *built = NULL;
    struct gate_answer answer;
    if (!pyaccess_key(judge_access(plan->context), plan->document, "built", &built)) {
        return false;
    }
    if (!json_is_truthy(built)) {
        return true;
    }
    struct gate_inputs inputs = {plan->document, built, &plan->modules, NULL, false};
    if (!mutants_judge_modules(plan->context, &inputs, &answer)) {
        return false;
    }
    json_set_literal(arena, metadata, "modules", answer.summaries);
    json_set_literal(arena, metadata, "approvals_used", answer.used);
    for (size_t i = 0; i < answer.findings->count; i++) {
        json_append(arena, plan->context->result->findings, answer.findings->items[i]);
    }
    return true;
}

static bool judge_plan(struct module_plan *plan)
{
    if (!head_plan(plan)) {
        return false;
    }
    if (plan->modules.count == 0) {
        bool put = mutants_put_tier(plan);
        put_empty(plan, "modules", JSON_OBJECT);
        return put && mutants_finish(plan);
    }
    if (!mutants_check_built(plan) || !mutants_put_tier(plan)) {
        return false;
    }
    json_set_literal(plan->context->arena, plan->context->result->metadata, "targets",
                     mutants_target_map(plan->context->arena, &plan->modules));
    put_empty(plan, "modules", JSON_OBJECT);
    put_empty(plan, "approvals_used", JSON_ARRAY);
    return judge_built(plan) && mutants_finish(plan);
}

bool mutants_judge(struct judge_context *context)
{
    bool not_applicable = false;
    struct module_plan plan;
    if (!role_judge_not_applicable(context, TASK_FRAMES, &not_applicable)) {
        return false;
    }
    if (not_applicable) {
        json_put_literal(context->arena, context->result->metadata, "modules", json_new(context->arena, JSON_OBJECT));
        return true;
    }
    return mutants_open_plan(context, &plan) && judge_plan(&plan);
}
