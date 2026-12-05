#include "witness_judge.h"

#include "build_judge.h"
#include "gitfacts.h"
#include "grade_policy.h"
#include "results.h"
#include "pyvalue.h"
#include "role_judge.h"
#include "test_ids.h"
#include "tests_gate.h"
#include "utf8.h"
#include "witness_bundle.h"
#include "witness_scope.h"

enum witness_frame_depth { TASK_FRAMES = 0, POLICY_FRAMES = 1, BUNDLE_FRAMES = 1 };

struct witness_inputs {
    struct text role;
    const char *policy;
    const struct json_value *witness;
    struct json_value *plan;
    struct text_set changed;
    struct layout layout;
    struct impl_map map;
    struct text_set listed;
    struct text_set bundled;
};

static bool changed_paths(struct judge_context *context, struct text_set *changed)
{
    const char *path = NULL;
    struct gitfacts facts;
    if (!judge_path(context, "gitfacts", &path) || !gitfacts_load(context->arena, path, &facts, context->failure)) {
        return false;
    }
    struct text *paths = arena_allocate(context->arena, (facts.changed_count + 1) * sizeof *paths);
    size_t count = 0;
    for (size_t i = 0; i < facts.changed_count; i++) {
        struct utf8_problem problem;
        if (!utf8_find_problem(facts.changed[i].path, &problem)) {
            paths[count++] = facts.changed[i].path;
        }
    }
    text_set_build(context->arena, paths, count, changed);
    return true;
}

static bool load_layout(struct judge_context *context, struct witness_inputs *inputs)
{
    struct json_value *document = NULL;
    return pyaccess_key(judge_access(context), inputs->plan, "layout", &document) &&
           mutants_plan_layout_of(judge_access(context), document, &inputs->layout);
}

static bool load_policy(struct judge_context *context, struct witness_inputs *inputs)
{
    struct grade_policy_source source = {inputs->policy, POLICY_FRAMES};
    struct json_value *document = NULL;
    return grade_policy_load(context, source, &document) && witness_impl_map(context, document, &inputs->map) &&
           grade_policy_labels(context, document, &inputs->listed);
}

static bool load_bundled(struct judge_context *context, struct witness_inputs *inputs)
{
    struct witness_bundle bundle;
    inputs->bundled.count = 0;
    if (inputs->witness == NULL || inputs->witness->kind != JSON_STRING) {
        return true;
    }
    struct bundle_source source = {arena_copy(context->arena, inputs->witness->string.bytes, inputs->witness->string.length),
                                   BUNDLE_FRAMES};
    if (!witness_bundle_load(context, source, &bundle)) {
        return false;
    }
    inputs->bundled = bundle.modules;
    return true;
}

static bool load_inputs(struct judge_context *context, struct witness_inputs *inputs)
{
    const char *plan = NULL;
    inputs->witness = json_get_literal(context->manifest->inputs, "witness");
    if (!role_judge_role(context, TASK_FRAMES, &inputs->role) || !judge_path(context, "policy", &inputs->policy) ||
        !judge_path(context, "plan", &plan) || !judge_read_json(context, plan, &inputs->plan)) {
        return false;
    }
    return changed_paths(context, &inputs->changed) && load_layout(context, inputs) && load_policy(context, inputs) &&
           load_bundled(context, inputs);
}

static void scope_report(struct judge_context *context, const struct witness_inputs *inputs, const struct text_set *scope,
                         const struct text_set *judged)
{
    struct arena *arena = context->arena;
    struct json_value *finding = judge_finding(context, "witness-scope", SEVERITY_INFO);
    json_put_text(arena, finding, "role", inputs->role);
    json_put_literal(arena, finding, "modules", text_set_json(arena, scope));
    json_put_literal(arena, finding, "judged", text_set_json(arena, judged));
    if (text_is(inputs->role, "test-author") && scope->count == 0) {
        finding = judge_finding(context, "no-new-tests", SEVERITY_ERROR);
        json_put_text(arena, finding, "role", inputs->role);
        json_put_literal(arena, finding, "modules", json_new(arena, JSON_ARRAY));
    }
    for (size_t i = 0; i < scope->count; i++) {
        if (!text_set_has(&inputs->bundled, scope->items[i])) {
            json_put_text(arena, judge_finding(context, "witness-missing", SEVERITY_ERROR), "module", scope->items[i]);
        }
    }
    json_put_text(arena, context->result->metadata, "role", inputs->role);
    json_put_literal(arena, context->result->metadata, "scope", text_set_json(arena, scope));
    json_put_literal(arena, context->result->metadata, "judged", text_set_json(arena, judged));
}

static bool scope_findings(struct judge_context *context, const struct witness_inputs *inputs, struct text_set *judged)
{
    struct text_set mutated = mutants_plan_mutated(context->arena, &inputs->layout, &inputs->listed);
    struct scope_inputs scoped = {inputs->role, &inputs->changed, &inputs->layout, &inputs->map, &mutated};
    struct text_set scope;
    if (!witness_impl_missing(context, &inputs->map, &mutated) || !witness_scope(context, &scoped, &scope)) {
        return false;
    }
    *judged = text_set_meet(context->arena, &scope, &inputs->bundled);
    scope_report(context, inputs, &scope, judged);
    return true;
}

bool witness_judge_scope(struct judge_context *context, struct text_set *judged)
{
    struct witness_inputs inputs;
    return load_inputs(context, &inputs) && scope_findings(context, &inputs, judged);
}

static bool scratch_run(struct judge_context *context, struct gate_result *scratch, const struct tests_inputs *inputs,
                        const struct json_value *status)
{
    struct gate_result *kept = context->result;
    result_start(context->arena, scratch, context->manifest->gate);
    context->result = scratch;
    bool judged = inputs != NULL ? tests_gate_judge(context, inputs) : build_judge_status(context, status);
    context->result = kept;
    return judged;
}

static bool mode_finding(struct judge_context *context, const char *mode, const struct json_value *item)
{
    struct json_value *rule = NULL;
    if (!pyaccess_key(judge_access(context), item, "rule", &rule) || !pyvalue_hashable(judge_access(context), rule)) {
        return false;
    }
    static const char *const replaced[] = {"rule", "mode"};
    struct json_value *copy = json_copy_without(context->arena, item, replaced, 2);
    rule = json_is_string(rule, "test-not-pass") ? json_literal(context->arena, "witness-test-not-pass") : rule;
    json_put_literal(context->arena, copy, "rule", rule);
    json_put_literal(context->arena, copy, "mode", json_literal(context->arena, mode));
    json_append(context->arena, context->result->findings, copy);
    return true;
}

static bool mode_tests(struct judge_context *context, const char *mode)
{
    const char *paths[3] = {NULL, NULL, NULL};
    struct text_set expected;
    struct results_files files;
    struct approval_set approvals;
    struct tests_inputs inputs = {&expected, NULL, &files, &approvals, false};
    struct gate_result scratch;
    if (!judge_path(context, mode, &paths[0]) || !judge_path(context, "expected", &paths[1]) ||
        !judge_path(context, "approvals", &paths[2]) || !test_ids_load(context, paths[1], &expected) ||
        !results_parse_directory(context->arena, paths[0], &files, context->failure) ||
        !approvals_load_resolved(context, paths[2], &approvals) || !scratch_run(context, &scratch, &inputs, NULL)) {
        return false;
    }
    for (size_t i = 0; i < scratch.findings->count; i++) {
        if (!mode_finding(context, mode, scratch.findings->items[i])) {
            return false;
        }
    }
    return true;
}

static bool all_tests(struct judge_context *context)
{
    return mode_tests(context, "release") && mode_tests(context, "san");
}

static bool witness_build(struct judge_context *context)
{
    static const char *const replaced[] = {"rule", "severity"};
    const char *path = NULL;
    struct json_value *status = NULL;
    struct gate_result scratch;
    struct arena *arena = context->arena;
    if (!judge_path(context, "status", &path) || !judge_read_json(context, path, &status) || !scratch_run(context, &scratch, NULL, status)) {
        return false;
    }
    json_put_literal(arena, context->result->metadata, "build", scratch.metadata);
    json_put_literal(arena, context->result->metadata, "equals_head", json_boolean(arena, false));
    for (size_t i = 0; i < scratch.findings->count; i++) {
        const struct json_value *item = scratch.findings->items[i];
        struct json_value *copy = json_copy_without(arena, item, replaced, 2);
        json_put_literal(arena, copy, "kind", json_get_literal(item, "rule"));
        json_put_literal(arena, copy, "rule", json_literal(arena, "witness-build-failed"));
        json_put_literal(arena, copy, "severity", json_literal(arena, "error"));
        json_append(arena, context->result->findings, copy);
    }
    return scratch.findings->count > 0 || all_tests(context);
}

static bool witness_head(struct judge_context *context)
{
    struct json_value *metadata = context->result->metadata;
    judge_finding(context, "witness-equals-head", SEVERITY_INFO);
    if (!all_tests(context)) {
        return false;
    }
    json_put_literal(context->arena, metadata, "executed_actions", json_integer(context->arena, 0));
    json_put_literal(context->arena, metadata, "cached_actions", json_integer(context->arena, 0));
    json_put_literal(context->arena, metadata, "equals_head", json_boolean(context->arena, true));
    return true;
}

bool witness_judge(struct judge_context *context)
{
    struct witness_inputs inputs;
    struct text_set judged;
    struct json_value *value = NULL;
    struct pyaccess access = judge_access(context);
    if (!load_inputs(context, &inputs) || !scope_findings(context, &inputs, &judged)) {
        return false;
    }
    if (judged.count == 0 || !result_passes(context->result)) {
        return true;
    }
    if (!pyaccess_key(access, inputs.plan, "manifest_sha256", &value)) {
        return false;
    }
    json_put_literal(context->arena, judge_finding(context, "witness-manifest", SEVERITY_INFO), "sha256", value);
    json_put_literal(context->arena, context->result->metadata, "manifest_sha256", value);
    if (!pyaccess_key(access, inputs.plan, "equals_head", &value)) {
        return false;
    }
    return json_is_truthy(value) ? witness_head(context) : witness_build(context);
}
