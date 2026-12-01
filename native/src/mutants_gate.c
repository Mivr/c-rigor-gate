#include "mutants_gate.h"

#include "judge_optional.h"
#include "mutants_perf.h"
#include "pyset.h"
#include "pyvalue.h"

#include <stdlib.h>
#include <string.h>

static const char head_kind[] = "equivalent-mutant";
static const char witness_kind[] = "witness-equivalent-mutant";

struct gate_state {
    struct judge_context *context;
    const struct gate_inputs *inputs;
    const struct gate_material *material;
    struct outcome_patterns patterns;
    struct approval_stems used;
    size_t used_capacity;
    struct gate_answer *answer;
};

static const struct planned_module *built_module(const struct planned_modules *built, struct text target)
{
    size_t low = 0;
    size_t high = built->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = text_compare(built->items[middle].target, target);
        if (order == 0) {
            return &built->items[middle];
        }
        low = order < 0 ? middle + 1 : low;
        high = order < 0 ? high : middle;
    }
    return NULL;
}

static const struct approval *covering(const struct gate_state *state, const struct planned_module *module, struct text ident)
{
    const struct approval *approval = approvals_covering(&state->material->approvals, state->inputs->witness ? witness_kind : head_kind, ident);
    if (approval != NULL || !state->inputs->witness || !text_set_has(state->inputs->head_kind, module->label)) {
        return approval;
    }
    return approvals_covering(&state->material->approvals, head_kind, ident);
}

static bool use_approval(struct gate_state *state, const struct approval *approval)
{
    if (state->used.count == state->used_capacity) {
        struct approval_stems grown;
        state->used_capacity = state->used_capacity * 2 + 16;
        approvals_stems_start(state->context->arena, &grown, state->used_capacity);
        if (state->used.count > 0) {
            memcpy(grown.items, state->used.items, state->used.count * sizeof *grown.items);
        }
        grown.count = state->used.count;
        state->used = grown;
    }
    return approvals_use(state->context, &state->used, approval);
}

static bool survivor_findings(struct gate_state *state, struct module_run *run, const struct planned_module *module)
{
    static const char *const keys[] = {"id", "line", "function", "operator", "original", "replacement"};
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        const struct mutant *mutant = &run->report->mutants[i];
        if (run->verdicts[i].kind != VERDICT_SURVIVED) {
            continue;
        }
        const struct approval *approval = covering(state, module, mutant->ident);
        if (approval != NULL && !use_approval(state, approval)) {
            return false;
        }
        struct json_value *finding = approval == NULL ? module_file_finding(run, "survived-mutant", mutant->file) : NULL;
        for (size_t j = 0; finding != NULL && j < sizeof keys / sizeof keys[0]; j++) {
            json_put_literal(run->context->arena, finding, keys[j], json_get_literal(mutant->document, keys[j]));
        }
    }
    return true;
}

static bool module_verdicts(struct gate_state *state, struct module_run *run, const struct planned_module *module, struct json_value **perf)
{
    struct module_perf inputs = {module, json_get(state->material->evidence, run->report->label)};
    module_functions(run);
    module_accounting(run);
    return outcome_baseline(run) && module_derive(run) && (module->perf_count == 0 || mutants_perf_apply(run, &inputs, perf));
}

static bool judge_module(struct gate_state *state, struct module_run *run, const struct planned_module *module)
{
    struct json_value *perf = NULL;
    if (!module_verdicts(state, run, module, &perf)) {
        return false;
    }
    module_blindness(run);
    module_skipped(run, &state->material->product);
    module_hidden(run);
    if (!survivor_findings(state, run, module)) {
        return false;
    }
    module_function_kinds(run);
    json_put(state->context->arena, state->answer->summaries, module->label, module_summary(run, perf));
    return true;
}

static bool judge_report(struct gate_state *state, const struct mutant_report *report)
{
    struct module_run run;
    const struct planned_module *module = built_module(&state->material->built, report->label);
    memset(&run, 0, sizeof run);
    run.context = state->context;
    run.report = report;
    run.patterns = &state->patterns;
    if (module != NULL) {
        return judge_module(state, &run, module);
    }
    module_finding(&run, "module-not-in-policy");
    return true;
}

static void missing_reports(struct gate_state *state)
{
    struct arena *arena = state->context->arena;
    struct text_set labels = {arena_allocate(arena, (state->material->reports.count + 1) * sizeof *labels.items), state->material->reports.count};
    for (size_t i = 0; i < state->material->reports.count; i++) {
        labels.items[i] = state->material->reports.items[i].label;
    }
    for (size_t i = 0; i < state->material->built.count; i++) {
        if (!text_set_has(&labels, state->material->built.items[i].target)) {
            struct json_value *finding = judge_finding(state->context, "policy-module-without-report", SEVERITY_ERROR);
            json_put_literal(arena, finding, "module", json_string(arena, state->material->built.items[i].target));
        }
    }
}

static bool used_kinds(struct gate_state *state, struct json_value *kinds, struct json_value *stems)
{
    struct pyset used;
    struct pyaccess access = judge_access(state->context);
    pyset_build(access.arena, state->used.items, state->used.count, &used);
    for (size_t i = 0; i < state->material->approvals.count; i++) {
        struct json_value *const *fields = state->material->approvals.valid[i].fields;
        if (!pyvalue_hashable(access, fields[APPROVAL_STEM])) {
            return false;
        }
        if (!pyset_has(&used, fields[APPROVAL_STEM])) {
            continue;
        }
        if (!pyvalue_hashable(access, fields[APPROVAL_KIND])) {
            return false;
        }
        json_append(access.arena, kinds, fields[APPROVAL_KIND]);
        json_append(access.arena, stems, fields[APPROVAL_STEM]);
    }
    return true;
}

static bool group_stems(struct gate_state *state, const struct json_value *kinds, const struct json_value *stems)
{
    struct pyaccess access = judge_access(state->context);
    struct json_value *groups = json_new(access.arena, JSON_OBJECT);
    for (size_t i = 0; i < kinds->count; i++) {
        struct json_value *group = json_get(groups, kinds->items[i]->string);
        if (group == NULL) {
            group = json_new(access.arena, JSON_ARRAY);
            json_put(access.arena, groups, kinds->items[i]->string, group);
        }
        json_append(access.arena, group, stems->items[i]);
    }
    for (size_t i = 0; i < groups->count; i++) {
        struct json_value *group = groups->members[i].value;
        if (!pyvalue_sort(access, group->items, group->count)) {
            return false;
        }
    }
    state->answer->used_by_kind = groups;
    return true;
}

static bool approvals_answer(struct gate_state *state)
{
    struct pyaccess access = judge_access(state->context);
    struct json_value *kinds = json_new(access.arena, JSON_ARRAY);
    struct json_value *stems = json_new(access.arena, JSON_ARRAY);
    struct json_value *sorted = NULL;
    return used_kinds(state, kinds, stems) && approvals_sorted_stems(state->context, &state->used, &state->answer->used) &&
           pyset_sorted(access, kinds->items, kinds->count, &sorted) && group_stems(state, kinds, stems);
}

static bool judge_reports(struct gate_state *state)
{
    const struct json_value *problems = state->material->approvals.problems;
    for (size_t i = 0; i < problems->count; i++) {
        json_append(state->context->arena, state->context->result->findings, problems->items[i]);
    }
    for (size_t i = 0; i < state->material->reports.count; i++) {
        if (!judge_report(state, &state->material->reports.items[i])) {
            return false;
        }
    }
    missing_reports(state);
    return approvals_answer(state);
}

static bool relabel(struct judge_context *context, const struct planned_modules *built)
{
    const struct json_value *findings = context->result->findings;
    for (size_t i = 0; i < findings->count; i++) {
        struct json_value *item = findings->items[i];
        struct json_value *module = NULL;
        bool labelled = false;
        if (!pycheck_contains(judge_access(context), item, "module", &labelled)) {
            return false;
        }
        if (!labelled) {
            continue;
        }
        if (!pyaccess_key(judge_access(context), item, "module", &module) || !pyvalue_hashable(judge_access(context), module)) {
            return false;
        }
        const struct planned_module *named = module->kind == JSON_STRING ? built_module(built, module->string) : NULL;
        if (named != NULL) {
            json_set_literal(context->arena, item, "module", json_string(context->arena, named->label));
        }
    }
    return true;
}

bool mutants_judge_material(struct judge_context *context, const struct gate_inputs *inputs, const struct gate_material *material,
                            struct gate_answer *answer)
{
    struct gate_state state;
    memset(&state, 0, sizeof state);
    state.context = context;
    state.inputs = inputs;
    state.material = material;
    state.answer = answer;
    answer->summaries = json_new(context->arena, JSON_OBJECT);
    return outcome_compile(context->arena, &state.patterns) && judge_reports(&state);
}

static bool load_material(struct judge_context *context, const struct gate_inputs *inputs, struct gate_material *material)
{
    struct text package = text_of("gate-mutants");
    const char *reports = NULL;
    const char *approvals = NULL;
    text_set_build(context->arena, &package, 1, &material->product.packages);
    return mutants_built_policy(context, inputs, &material->built) && judge_path(context, "reports", &reports) &&
           mutants_load_reports(context, reports, &material->reports) && judge_path(context, "approvals", &approvals) &&
           approvals_load_resolved(context, approvals, &material->approvals) &&
           mutants_load_evidence(context, judge_optional_path(context, "perf_results"), &material->evidence) &&
           judge_plan_key(context, inputs->plan, "product_cell", &material->product.cell);
}

bool mutants_judge_modules(struct judge_context *context, const struct gate_inputs *inputs, struct gate_answer *answer)
{
    struct gate_material material;
    struct gate_result scratch;
    struct gate_result *kept = context->result;
    memset(&material, 0, sizeof material);
    result_start(context->arena, &scratch, context->manifest->gate);
    context->result = &scratch;
    bool judged = load_material(context, inputs, &material) && mutants_judge_material(context, inputs, &material, answer) &&
                  relabel(context, &material.built);
    context->result = kept;
    answer->findings = scratch.findings;
    return judged;
}
