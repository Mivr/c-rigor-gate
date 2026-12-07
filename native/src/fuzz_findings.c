#include "fuzz.h"

#include "pycheck.h"

#include <stdlib.h>
#include <string.h>

struct fuzz_target {
    const struct facts *facts;
    const struct fuzz_module **deps;
    size_t dep_count;
};

static struct json_value *target_finding(struct fuzz_run *run, const char *rule, enum severity severity, struct text target)
{
    struct json_value *finding = judge_finding(run->context, rule, severity);
    json_put_literal(run->context->arena, finding, "target", json_string(run->context->arena, target));
    return finding;
}

static int compare_result(const void *key, const void *item)
{
    return text_compare(*(const struct text *)key, ((const struct fuzz_result *)item)->label);
}

static const struct fuzz_result *result_find(const struct fuzz_run *run, struct text label)
{
    return run->results.count == 0 ? NULL : bsearch(&label, run->results.items, run->results.count, sizeof *run->results.items, compare_result);
}

static bool check_facts(struct fuzz_run *run)
{
    for (size_t i = 0; i < run->required.count; i++) {
        if (facts_find(&run->facts, run->required.items[i].label) == NULL) {
            const char *why = fuzz_why(run->context->arena, "module ", run->required.items[i].label, " has no facts");
            return fuzz_fail(run->context, text_of("policy"), why);
        }
    }
    for (size_t i = 0; i < run->results.count; i++) {
        const struct facts *facts = facts_find(&run->facts, run->results.items[i].label);
        if (facts == NULL || !text_is(facts->kind, "c_fuzz")) {
            return fuzz_fail(run->context, run->results.items[i].label,
                             "a fuzz result for something that is not a c_fuzz target of the facts");
        }
    }
    return true;
}

static void target_deps(struct fuzz_run *run, struct fuzz_target *target)
{
    const struct text_set *deps = &target->facts->deps;
    target->deps = arena_allocate(run->context->arena, (deps->count + 1) * sizeof *target->deps);
    target->dep_count = 0;
    for (size_t i = 0; i < deps->count; i++) {
        const struct fuzz_module *module = fuzz_module_find(&run->required, deps->items[i]);
        if (module != NULL) {
            target->deps[target->dep_count++] = module;
        }
    }
}

static struct text_set references_of(struct arena *arena, const struct facts *facts)
{
    size_t count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        count += facts->units[i].undefined.count;
    }
    struct text *all = arena_allocate(arena, (count + 1) * sizeof *all);
    count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        for (size_t j = 0; j < facts->units[i].undefined.count; j++) {
            all[count++] = facts->units[i].undefined.items[j];
        }
    }
    struct text_set set;
    text_set_build(arena, all, count, &set);
    return set;
}

static bool meets(const struct text_set *left, const struct text_set *right)
{
    const struct text_set *small = left->count <= right->count ? left : right;
    const struct text_set *large = small == left ? right : left;
    for (size_t i = 0; i < small->count; i++) {
        if (text_set_has(large, small->items[i])) {
            return true;
        }
    }
    return false;
}

static const struct text_set *module_exports(struct fuzz_run *run, const struct fuzz_module *found)
{
    struct fuzz_module *module = &run->required.items[found - run->required.items];
    if (!module->has_exports) {
        module->exports = facts_exports(run->context->arena, facts_find(&run->facts, module->label));
        module->has_exports = true;
    }
    return &module->exports;
}

static void harness_findings(struct fuzz_run *run, const struct fuzz_target *target, bool *fuzzed)
{
    struct text_set called = references_of(run->context->arena, target->facts);
    for (size_t i = 0; i < target->dep_count; i++) {
        fuzzed[target->deps[i] - run->required.items] = true;
        if (!meets(module_exports(run, target->deps[i]), &called)) {
            struct json_value *finding = target_finding(run, "fuzz-harness-no-call", SEVERITY_ERROR, target->facts->label);
            json_put_literal(run->context->arena, finding, "module", json_string(run->context->arena, target->deps[i]->label));
        }
    }
}

static long long target_demand(const struct fuzz_target *target)
{
    long long demand = 0;
    for (size_t i = 0; i < target->dep_count; i++) {
        demand = target->deps[i]->runs > demand ? target->deps[i]->runs : demand;
    }
    return demand;
}

static void crash_finding(struct fuzz_run *run, const struct fuzz_result *result)
{
    struct arena *arena = run->context->arena;
    struct json_value *finding = target_finding(run, "fuzz-crash", SEVERITY_ERROR, result->label);
    json_put_literal(arena, finding, "phase", json_string(arena, result->phase));
    json_put_literal(arena, finding, "reproducer_sha256", json_string(arena, result->reproducer));
    json_put_literal(arena, finding, "top_frame", json_string(arena, result->top_frame));
    if (result->frame_refused.length > 0) {
        json_put_literal(arena, finding, "frame_refused", json_string(arena, result->frame_refused));
    }
}

static void budget_findings(struct fuzz_run *run, const struct fuzz_result *result, long long demand)
{
    struct arena *arena = run->context->arena;
    if (json_integer_compare(result->runs_done, result->budget) < 0) {
        struct json_value *finding = target_finding(run, "fuzz-budget-short", SEVERITY_ERROR, result->label);
        json_put_literal(arena, finding, "budget", result->budget);
        json_put_literal(arena, finding, "runs_done", result->runs_done);
    }
    if (json_natural_below(result->runs_done, demand)) {
        target_finding(run, "fuzz-short", SEVERITY_ERROR, result->label);
    }
}

static void run_findings(struct fuzz_run *run, const struct fuzz_result *result, long long demand)
{
    if (!result->passed) {
        crash_finding(run, result);
    } else {
        budget_findings(run, result, demand);
    }
    if (json_integer_compare(result->budget, result->tier_budget) < 0) {
        struct json_value *finding = target_finding(run, "fuzz-budget-declared", SEVERITY_INFO, result->label);
        json_put_literal(run->context->arena, finding, "budget", result->budget);
    }
    if (json_number_equals(result->corpus_files, 0)) {
        target_finding(run, "fuzz-empty-corpus", SEVERITY_INFO, result->label);
    }
}

static void target_findings(struct fuzz_run *run, const struct facts *facts, bool *fuzzed)
{
    struct fuzz_target target = {facts, NULL, 0};
    target_deps(run, &target);
    harness_findings(run, &target, fuzzed);
    const struct fuzz_result *result = result_find(run, facts->label);
    if (result != NULL) {
        run_findings(run, result, target_demand(&target));
    } else if (target.dep_count > 0) {
        target_finding(run, "fuzz-not-run", SEVERITY_ERROR, facts->label);
    }
}

static void regression_findings(struct fuzz_run *run, const struct regression *regression)
{
    const struct fuzz_result *result = result_find(run, regression->label);
    if (result != NULL && !result->passed && text_is(result->phase, "replay")) {
        return;
    }
    for (size_t i = 0; i < regression->values.count; i++) {
        if (result == NULL || !text_set_has(&result->replayed, regression->values.items[i])) {
            struct json_value *finding = target_finding(run, "fuzz-regression-missing", SEVERITY_ERROR, regression->label);
            json_put_literal(run->context->arena, finding, "sha256", json_string(run->context->arena, regression->values.items[i]));
        }
    }
}

bool fuzz_judge_results(struct fuzz_run *run)
{
    if (!check_facts(run)) {
        return false;
    }
    bool *fuzzed = arena_allocate(run->context->arena, (run->required.count + 1) * sizeof *fuzzed);
    memset(fuzzed, 0, (run->required.count + 1) * sizeof *fuzzed);
    for (size_t i = 0; i < run->facts.count; i++) {
        if (text_is(run->facts.items[i].kind, "c_fuzz")) {
            target_findings(run, &run->facts.items[i], fuzzed);
        }
    }
    for (size_t i = 0; i < run->required.count; i++) {
        if (!fuzzed[i]) {
            struct json_value *finding = judge_finding(run->context, "fuzz-missing", SEVERITY_ERROR);
            json_put_literal(run->context->arena, finding, "module", json_string(run->context->arena, run->required.items[i].label));
        }
    }
    for (size_t i = 0; i < run->regressions.count; i++) {
        regression_findings(run, &run->regressions.items[i]);
    }
    return true;
}
