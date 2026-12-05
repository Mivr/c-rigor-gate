#include "mutants_witness.h"

#include "judge_optional.h"
#include "mutants_gate.h"
#include "pyvalue.h"

#include <string.h>

enum witness_frames { LISTED_FRAMES = 2 };

static bool filter_modules(struct witness_plan *plan, const struct label_filter *filter)
{
    struct planned_modules *modules = &plan->base.modules;
    size_t kept = 0;
    for (size_t i = 0; i < modules->count; i++) {
        bool judged = false;
        if (!label_filter_has(judge_access(plan->base.context), filter, modules->items[i].label, &judged)) {
            return false;
        }
        modules->items[kept] = modules->items[i];
        kept += judged ? 1 : 0;
    }
    modules->count = kept;
    return true;
}

static bool filter_findings(struct witness_plan *plan, const struct label_filter *filter, const struct json_value *found)
{
    struct judge_context *context = plan->base.context;
    for (size_t i = 0; i < found->count; i++) {
        const struct json_value *module = json_get_literal(found->items[i], "module");
        bool judged = false;
        bool known = module != NULL ? label_filter_has(judge_access(context), filter, module->string, &judged)
                                    : pyvalue_contains(judge_access(context), filter->container, json_new(context->arena, JSON_NULL), &judged);
        if (!known) {
            return false;
        }
        if (judged) {
            json_append(context->arena, context->result->findings, found->items[i]);
        }
    }
    return true;
}

static bool choose_judged(struct witness_plan *plan)
{
    struct judge_context *context = plan->base.context;
    struct gate_result *kept = context->result;
    struct gate_result scratch;
    struct layout layout;
    struct plan_inputs inputs = {&layout, &plan->listed, NULL};
    if (!mutants_plan_layout(&plan->base, &layout)) {
        return false;
    }
    result_start(context->arena, &scratch, context->manifest->gate);
    context->result = &scratch;
    bool chosen = mutants_choose(context, &inputs, &plan->base.modules);
    context->result = kept;
    struct label_filter filter = label_filter_of(context->arena, plan->judged);
    return chosen && filter_modules(plan, &filter) && filter_findings(plan, &filter, scratch.findings);
}

static bool witness_modules(struct witness_plan *plan)
{
    struct judge_context *context = plan->base.context;
    if (!pyaccess_key(judge_access(context), plan->base.document, "judged", &plan->judged)) {
        return false;
    }
    json_put_literal(context->arena, judge_finding(context, "witness-scope", SEVERITY_INFO), "modules", plan->judged);
    bool judged = json_is_truthy(plan->judged);
    if (judged && (!choose_judged(plan) || !mutants_put_tier(&plan->base))) {
        return false;
    }
    if (judged) {
        witness_put(plan, "scope", plan->judged);
    }
    witness_put(plan, "modules", json_new(context->arena, JSON_OBJECT));
    witness_put(plan, "approvals_used", json_new(context->arena, JSON_ARRAY));
    return plan->base.modules.count == 0 || witness_compare_head(plan);
}

bool witness_same(struct witness_plan *plan, struct text_set *same)
{
    struct judge_context *context = plan->base.context;
    const struct planned_modules *modules = &plan->base.modules;
    struct json_value *container = NULL;
    same->items = arena_allocate(context->arena, (modules->count + 1) * sizeof *same->items);
    same->count = 0;
    if (!pyaccess_key(judge_access(context), plan->base.document, "same", &container)) {
        return false;
    }
    struct label_filter filter = label_filter_of(context->arena, container);
    for (size_t i = 0; i < modules->count; i++) {
        bool found = false;
        if (!label_filter_has(judge_access(context), &filter, modules->items[i].label, &found)) {
            return false;
        }
        same->items[same->count] = modules->items[i].label;
        same->count += found ? 1 : 0;
    }
    return true;
}

static bool put_answer(struct witness_plan *plan, const struct gate_answer *answer)
{
    struct judge_context *context = plan->base.context;
    struct json_value *modules = json_new(context->arena, JSON_OBJECT);
    for (size_t i = 0; i < answer->findings->count; i++) {
        if (!witness_renamed(context, answer->findings->items[i], context->result->findings)) {
            return false;
        }
    }
    for (size_t i = 0; i < answer->summaries->count; i++) {
        struct json_value *redacted = NULL;
        if (!witness_redacted(context, answer->summaries->members[i].value, &redacted)) {
            return false;
        }
        json_put(context->arena, modules, answer->summaries->members[i].key, redacted);
    }
    witness_put(plan, "modules", modules);
    witness_put(plan, "approvals_used", answer->used);
    witness_put(plan, "approvals_used_by_kind", answer->used_by_kind);
    return true;
}

static bool judge_modules(struct witness_plan *plan)
{
    struct judge_context *context = plan->base.context;
    struct json_value *accepted = json_new(context->arena, JSON_ARRAY);
    struct gate_inputs inputs = {plan->base.document, NULL, &plan->base.modules, NULL, true};
    struct gate_answer answer;
    struct text_set same;
    if (!mutants_check_built(&plan->base) || !witness_same(plan, &same)) {
        return false;
    }
    for (size_t i = 0; i < same.count; i++) {
        json_append(context->arena, accepted, json_string(context->arena, same.items[i]));
    }
    witness_put(plan, "targets", mutants_target_map(context->arena, &plan->base.modules));
    witness_put(plan, "head_approvals_accepted", accepted);
    witness_put(plan, "approvals_used_by_kind", json_new(context->arena, JSON_OBJECT));
    inputs.head_kind = &same;
    if (!judge_plan_key(context, plan->base.document, "built", &inputs.built)) {
        return false;
    }
    return !json_is_truthy(inputs.built) || (mutants_judge_modules(context, &inputs, &answer) && put_answer(plan, &answer));
}

static bool read_head(struct judge_context *context, const struct json_value **head)
{
    const char *path = judge_optional_path(context, "head");
    struct json_value *document = NULL;
    if (path != NULL && !judge_read_json(context, path, &document)) {
        return false;
    }
    *head = document != NULL && document->kind != JSON_NULL ? document : NULL;
    return true;
}

static bool open_witness(struct judge_context *context, struct witness_plan *plan)
{
    memset(plan, 0, sizeof *plan);
    return mutants_open_plan(context, &plan->base) && read_head(context, &plan->head) &&
           mutants_listed(context, LISTED_FRAMES, &plan->listed) && witness_modules(plan);
}

bool mutants_witness_planned(struct judge_context *context, struct planned_modules *modules)
{
    struct witness_plan plan;
    bool planned = open_witness(context, &plan);
    *modules = plan.base.modules;
    return planned;
}

bool mutants_witness_judge(struct judge_context *context)
{
    struct witness_plan plan;
    if (!open_witness(context, &plan)) {
        return false;
    }
    return (plan.base.modules.count == 0 || judge_modules(&plan)) && mutants_finish(&plan.base);
}

void witness_put(struct witness_plan *plan, const char *key, struct json_value *value)
{
    json_set_literal(plan->base.context->arena, plan->base.context->result->metadata, key, value);
}
