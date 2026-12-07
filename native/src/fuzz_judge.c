#include "fuzz_judge.h"

#include "applicability_table.h"
#include "buffer.h"
#include "fuzz.h"
#include "judge_optional.h"
#include "native_text.h"
#include "plan_failed.h"
#include "product_cell.h"
#include "pyrepr.h"
#include "role_judge.h"

#include <string.h>

enum fuzz_frames { TASK_FRAMES = 1, POLICY_FRAMES = 2, REPORT_FRAMES = 0 };

static bool compile_patterns(struct arena *arena, struct fuzz_patterns *patterns)
{
    return regex_compile(arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &patterns->label) &&
           regex_compile(arena, "[0-9a-f]{64}", &patterns->sha) && regex_compile(arena, "pass|fail rc=[0-9]+", &patterns->verdict);
}

static void put_metadata(struct fuzz_run *run)
{
    struct arena *arena = run->context->arena;
    struct json_value *modules = json_new(arena, JSON_ARRAY);
    struct json_value *targets = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < run->required.count; i++) {
        json_append(arena, modules, json_string(arena, run->required.items[i].label));
    }
    for (size_t i = 0; i < run->results.count; i++) {
        const struct fuzz_result *result = &run->results.items[i];
        struct json_value *row = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, row, "corpus_files", result->corpus_files);
        json_put_literal(arena, row, "phase", json_string(arena, result->phase));
        json_put_literal(arena, row, "replayed", json_integer(arena, (long long)result->replayed.count));
        json_put_literal(arena, row, "runs_done", result->runs_done);
        json_put(arena, targets, result->label, row);
    }
    json_put_literal(arena, run->context->result->metadata, "required_modules", modules);
    json_put_literal(arena, run->context->result->metadata, "targets", targets);
}

static bool refuse_root(struct fuzz_run *run, const struct fuzz_inputs *inputs)
{
    struct buffer why;
    buffer_start(&why, run->context->arena);
    buffer_add_string(&why, "the cell root ");
    pyrepr_text(&why, native_text_decode(run->context->arena, inputs->product_root));
    buffer_add_string(&why, " is neither the project root nor the directory of the cell ");
    pyrepr_text(&why, run->cell);
    buffer_add_byte(&why, '\0');
    return fuzz_fail(run->context, text_of("--product-root"), why.bytes);
}

static bool read_root(struct fuzz_run *run, const struct fuzz_inputs *inputs)
{
    const char *root = inputs->product_root;
    run->cell = native_text_decode(run->context->arena, inputs->product_cell);
    run->cell_is_root = strcmp(root, ".") == 0;
    if (run->cell.length == 0) {
        return fuzz_fail(run->context, text_of("--product-root"), "no product cell");
    }
    root += strncmp(root, "./", 2) == 0 ? 2 : 0;
    bool named = strcmp(root, inputs->product_cell) == 0 && strchr(root, '/') == NULL;
    return run->cell_is_root || named || refuse_root(run, inputs);
}

static bool read_tier(struct fuzz_run *run, const char *tier)
{
    run->tier_budget = 0;
    if (tier == NULL) {
        return true;
    }
    run->tier_budget = strcmp(tier, "merge") == 0 ? FUZZ_MERGE_RUNS : 0;
    run->tier_budget = strcmp(tier, "nightly") == 0 ? FUZZ_NIGHTLY_RUNS : run->tier_budget;
    return run->tier_budget != 0 || fuzz_fail(run->context, text_of("tier"), "must be merge or nightly");
}

static bool run_gate(struct fuzz_run *run, const struct fuzz_inputs *inputs, size_t policy_frames)
{
    run->required.count = 0;
    if (!fuzz_load_policy(run, inputs->policy, policy_frames) ||
        !facts_load_directory(run->context->arena, inputs->facts, &run->facts, run->context->failure) || !read_root(run, inputs) ||
        !read_tier(run, inputs->tier) || !fuzz_load_results(run, inputs->results) || !fuzz_load_regressions(run, inputs->regressions) ||
        !fuzz_judge_results(run)) {
        return false;
    }
    put_metadata(run);
    return true;
}

static bool gate_paths(struct judge_context *context, struct fuzz_inputs *inputs)
{
    inputs->regressions = judge_optional_path(context, "regressions");
    return judge_path(context, "policy", &inputs->policy) && judge_path(context, "facts", &inputs->facts) &&
           judge_path(context, "results", &inputs->results);
}

static bool first_policy(struct fuzz_run *run)
{
    const char *table = judge_optional_path(run->context, "applicability");
    const char *policy = NULL;
    if (!judge_path(run->context, "policy", &policy) || !compile_patterns(run->context->arena, &run->patterns)) {
        return false;
    }
    if (table != NULL && !applicability_table_load(run->context, table, &run->table)) {
        return false;
    }
    return fuzz_load_policy(run, policy, POLICY_FRAMES);
}

static bool judge_runs(struct fuzz_run *run, const struct json_value *plan)
{
    struct judge_context *context = run->context;
    const struct json_value *cell = NULL;
    const struct json_value *tier = NULL;
    struct fuzz_inputs inputs;
    if (!judge_plan_key(context, plan, "product_cell", &cell) || !judge_plan_key(context, plan, "tier", &tier) || !gate_paths(context, &inputs) ||
        !product_cell_checked(context, cell, &run->cell)) {
        return false;
    }
    inputs.product_cell = arena_copy(context->arena, run->cell.bytes, run->cell.length);
    inputs.product_root = inputs.product_cell;
    inputs.tier = json_is_string(tier, "merge") ? "merge" : json_is_string(tier, "nightly") ? "nightly" : "";
    struct plan_rules rules = {"fuzz-not-run", "fuzz-build-failed"};
    return run_gate(run, &inputs, POLICY_FRAMES + 1) && plan_failed_findings(context, plan, &rules);
}

static bool judge_plan(struct fuzz_run *run, const struct json_value *plan)
{
    struct judge_context *context = run->context;
    const struct json_value *targets = NULL;
    if (!first_policy(run) || !judge_plan_key(context, plan, "targets", &targets)) {
        return false;
    }
    if (json_is_truthy(targets) || run->required.count > 0) {
        return judge_runs(run, plan);
    }
    judge_finding(context, "no-fuzz-targets", SEVERITY_INFO);
    json_put_literal(context->arena, context->result->metadata, "targets", json_new(context->arena, JSON_OBJECT));
    return true;
}

bool fuzz_report(struct judge_context *context, const struct fuzz_inputs *inputs)
{
    struct fuzz_run run;
    memset(&run, 0, sizeof run);
    run.context = context;
    return compile_patterns(context->arena, &run.patterns) &&
           (inputs->applicability == NULL || applicability_table_load(context, inputs->applicability, &run.table)) &&
           run_gate(&run, inputs, REPORT_FRAMES);
}

bool fuzz_judge(struct judge_context *context)
{
    bool not_applicable = false;
    const char *path = NULL;
    struct json_value *plan = NULL;
    const struct json_value *query = NULL;
    if (!role_judge_not_applicable(context, TASK_FRAMES, &not_applicable) || not_applicable) {
        json_put_literal(context->arena, context->result->metadata, "targets", json_new(context->arena, JSON_OBJECT));
        return not_applicable;
    }
    if (!judge_path(context, "plan", &path) || !judge_read_json(context, path, &plan) ||
        !judge_plan_key(context, plan, "query", &query)) {
        return false;
    }
    if (!json_is_string(query, "ok")) {
        judge_finding(context, "query-failed", SEVERITY_ERROR);
        return true;
    }
    struct fuzz_run run;
    memset(&run, 0, sizeof run);
    run.context = context;
    return judge_plan(&run, plan);
}
