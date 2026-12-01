#include "mutants_judge.h"

#include "buffer.h"
#include "mutants_gate.h"
#include "pyrepr.h"
#include "pyset.h"
#include "pyvalue.h"

static struct json_value *labels_of(struct arena *arena, const struct planned_modules *modules)
{
    struct json_value *labels = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < modules->count; i++) {
        json_append(arena, labels, json_string(arena, modules->items[i].label));
    }
    return labels;
}

static bool check_modules(struct module_plan *plan)
{
    struct judge_context *context = plan->context;
    const struct json_value *labels = labels_of(context->arena, &plan->modules);
    struct json_value *built = NULL;
    if (!pyaccess_key(judge_access(context), plan->document, "modules", &built)) {
        return false;
    }
    if (pyvalue_equal(built, labels)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "mutants: the planner built ");
    pystr_value(&message, built);
    buffer_add_string(&message, ", the judge mutates ");
    pyrepr_value(&message, labels);
    return judge_internal_error(context, buffer_text(&message));
}

static bool flatten(struct judge_context *context, const struct json_value *chunks, struct json_value **flat)
{
    const struct json_value *lists = NULL;
    *flat = json_new(context->arena, JSON_ARRAY);
    if (!pyaccess_items(judge_access(context), chunks, &lists)) {
        return false;
    }
    for (size_t i = 0; i < lists->count; i++) {
        const struct json_value *chunk = NULL;
        if (!pyaccess_items(judge_access(context), lists->items[i], &chunk)) {
            return false;
        }
        for (size_t j = 0; j < chunk->count; j++) {
            json_append(context->arena, *flat, chunk->items[j]);
        }
    }
    return true;
}

static bool covers_modules(const struct json_value *sorted, size_t modules)
{
    bool covers = sorted->count == modules;
    for (size_t i = 0; covers && i < modules; i++) {
        covers = json_number_equals(sorted->items[i], (long long)i);
    }
    return covers;
}

static bool check_chunks(struct module_plan *plan, struct json_value **flat)
{
    struct judge_context *context = plan->context;
    struct json_value *chunks = NULL;
    if (!pyaccess_key(judge_access(context), plan->document, "chunks", &chunks) || !flatten(context, chunks, flat) ||
        !pyvalue_sort(judge_access(context), (*flat)->items, (*flat)->count)) {
        return false;
    }
    if (covers_modules(*flat, plan->modules.count)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "mutants: the chunks ");
    pystr_value(&message, chunks);
    buffer_add_string(&message, " are not the ");
    buffer_add_unsigned(&message, plan->modules.count);
    buffer_add_string(&message, " modules built");
    return judge_internal_error(context, buffer_text(&message));
}

static bool plan_set(struct module_plan *plan, const char *key, struct pyset *set)
{
    struct pyaccess access = judge_access(plan->context);
    struct json_value *value = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(access, plan->document, key, &value) || !pyvalue_hashable_items(access, value, &items)) {
        return false;
    }
    pyset_build(access.arena, items->items, items->count, set);
    return true;
}

static bool failed_module(struct module_plan *plan, const char *rule, const struct json_value *index)
{
    const struct planned_module *module = NULL;
    if (!mutants_module_at(plan->context, &plan->modules, index, &module)) {
        return false;
    }
    struct json_value *finding = judge_finding(plan->context, rule, SEVERITY_ERROR);
    json_put_literal(plan->context->arena, finding, "module", json_string(plan->context->arena, module->label));
    return true;
}

bool mutants_check_built(struct module_plan *plan)
{
    struct json_value *indexes = NULL;
    struct pyset built;
    struct pyset perf_failed;
    if (!check_modules(plan) || !check_chunks(plan, &indexes) || !plan_set(plan, "built", &built) ||
        !plan_set(plan, "perf_failed", &perf_failed)) {
        return false;
    }
    for (size_t i = 0; i < indexes->count; i++) {
        const struct json_value *index = indexes->items[i];
        if (!pyset_has(&built, index) && !failed_module(plan, "mutants-build-failed", index)) {
            return false;
        }
        if (pyset_has(&perf_failed, index) && !failed_module(plan, "perf-build-failed", index)) {
            return false;
        }
    }
    return true;
}
