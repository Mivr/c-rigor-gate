#include "later.h"

#include "file_io.h"
#include "inputs.h"
#include "left_to_judge.h"
#include "mutants_judge.h"
#include "oracle_judge.h"
#include "packages.h"
#include "perf_targets_judge.h"
#include "planner.h"
#include "product_files.h"
#include "stage_parts.h"
#include "tree_daemon.h"
#include "toolchain.h"
#include "witness_choice.h"

#include <string.h>

static const char *const built[] = {"toolchain", "assemble", "buckfiles", "build", "tests-release", "tests-san"};
static const char *const laid_out[] = {"toolchain", "assemble", "buckfiles"};

enum { BUILT_COUNT = sizeof built / sizeof built[0], LAID_OUT_COUNT = sizeof laid_out / sizeof laid_out[0] };
enum { MODULES_PER_PART = 12, PARTS_AT_ONCE = 3 };

bool later_write_perf(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    const struct perf_frames frames = {0, 0};
    struct planner planner;
    struct perf_bundle bundle;
    struct perf_targets targets;
    memset(&bundle, 0, sizeof bundle);
    planner_open(grading, "perf", &planner);
    planner_give_common(grading, &planner);
    if (!perf_targets_of(&planner.context, frames, &bundle, &targets)) {
        left_to_judge_note(grading, "perf", &planner.problem);
        return true;
    }
    grade->has_perf_targets = targets.count > 0;
    return targets.count == 0 || packages_write_perf(grading, &targets, &bundle);
}

static bool write_mutants(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    struct planner planner;
    struct planned_modules modules;
    planner_open(grading, "mutants", &planner);
    planner_give_common(grading, &planner);
    planner_give(&planner, "plan", grade->witness.tests_plan);
    if (!mutants_planned(&planner.context, &modules)) {
        left_to_judge_note(grading, "mutants", &planner.problem);
        return true;
    }
    grade->mutant_modules = modules.count;
    return modules.count == 0 || packages_write_mutants(grading, "tree", &modules, &grade->mutants_package);
}

static struct text_set due_traces(struct arena *arena, const struct oracle_run *run)
{
    struct text *idents = arena_allocate(arena, (run->bundle.count + 1) * sizeof *idents);
    struct text_set every;
    for (size_t i = 0; i < run->bundle.count; i++) {
        idents[i] = run->bundle.items[i].ident;
    }
    text_set_build(arena, idents, run->bundle.count, &every);
    return text_set_minus(arena, &every, &run->excluded.traces);
}

static bool write_oracle(const struct grade *grade)
{
    const struct grading *grading = grade->grading;
    const struct oracle_inputs inputs = {product_files_find(grading, "oracle-policy.toml"), grading->options.oracle,
                                         product_files_find(grading, "oracle-normalise.toml"), product_files_find(grading, "oracle-excluded.toml"), NULL, 0};
    struct planner planner;
    if (grading->options.oracle == NULL) {
        return true;
    }
    planner_open(grading, "oracle", &planner);
    struct oracle_run *run = oracle_start(&planner.context);
    if (run == NULL || !oracle_load_inputs(run, &inputs)) {
        left_to_judge_note(grading, "oracle", &planner.problem);
        return true;
    }
    if (run->policy.replayer.length == 0) {
        return grading_refuse(grading, "an oracle bundle needs `replayer` in oracle-policy.toml", text_of(""));
    }
    struct text_set due = due_traces(grading->arena, run);
    return due.count == 0 || packages_write_oracle(grading, run->policy.replayer, &due);
}

static void ask(const struct grade *grade, struct json_value *gates, const char *gate, bool is_due)
{
    if (is_due && grade_wants(grade, gate)) {
        json_append(grade->grading->arena, gates, json_literal(grade->grading->arena, gate));
    }
}

static bool is_head_enough(const struct grade *grade)
{
    return !grade->witness.is_assembled || grade->witness.equals_head;
}

static struct json_value *gates_due(const struct grade *grade, bool is_built)
{
    const struct grading *grading = grade->grading;
    struct json_value *gates = json_new(grading->arena, JSON_ARRAY);
    bool has_witness = grade->witness.mutants_plan != NULL && is_head_enough(grade);
    ask(grade, gates, "fuzz", is_built && (grade->has_table || grading->is_test_author));
    ask(grade, gates, "sim", is_built && (grade->has_table || !grade->sim.needs_table || grading->is_test_author));
    ask(grade, gates, "oracle", is_built);
    ask(grade, gates, "perf", grading_passed(grading, "assemble") && (is_built || !grade->has_perf_targets || grading->is_test_author));
    ask(grade, gates, "mutants", is_built);
    ask(grade, gates, "witness-tests", has_witness);
    ask(grade, gates, "mutants-witness", has_witness);
    return gates;
}

static struct json_value *common_plan(const struct grade *grade, struct json_value *gates)
{
    struct arena *arena = grade->grading->arena;
    struct json_value *plan = json_new(arena, JSON_OBJECT);
    const struct json_value *apart = grade->layout == NULL ? NULL : json_get_literal(grade->layout, "apart");
    json_put_literal(arena, plan, "apart", json_new(arena, JSON_ARRAY));
    for (size_t i = 0; apart != NULL && i < apart->count; i++) {
        json_append(arena, json_get_literal(plan, "apart"), apart->items[i]);
    }
    json_put_literal(arena, plan, "build", json_boolean(arena, grading_passed(grade->grading, "toolchain")));
    json_put_literal(arena, plan, "gates", gates);
    json_put_literal(arena, plan, "sim_needs_facts", json_boolean(arena, grade->sim.needs_facts));
    json_put_literal(arena, plan, "soak", grade->sim.soak);
    return plan;
}

static bool copy_input(const struct grading *grading, const char *tree, const char *name, const char *source)
{
    struct input_file file = {name, text_of("")};
    return source == NULL || (file_read(grading->arena, source, &file.data, grading->failure) && inputs_add(grading, tree, &file));
}

static void choose_witness(struct grade *grade)
{
    bool is_due = grade->witness.tests_plan != NULL && grade_all_passed(grade, laid_out, LAID_OUT_COUNT) && grade_wants(grade, "witness-tests");
    if (is_due && !witness_choice_make(grade)) {
        grade_keep_problem(grade, "witness-tests", &grade->witness_problem);
        grade->witness.mutants_plan = NULL;
    }
}

static bool write_packages(struct grade *grade)
{
    return (!grade_wants(grade, "mutants") || write_mutants(grade)) && (!grade_wants(grade, "oracle") || write_oracle(grade));
}

static bool prepare(struct grade *grade, bool is_built)
{
    const struct grading *grading = grade->grading;
    if (grade->layout != NULL && !witness_choice_open(grade)) {
        return false;
    }
    choose_witness(grade);
    return copy_input(grading, "tree", "applicability.json", grade->has_table ? grading_path(grading, "applicability.json") : NULL) &&
           copy_input(grading, "tree", "witness-tests.plan.json", grade->witness.tests_plan) &&
           (!is_built || grading->is_test_author || write_packages(grade));
}

static bool is_asked(const struct json_value *gates, const char *gate)
{
    bool is_asked = false;
    for (size_t i = 0; i < gates->count; i++) {
        is_asked = is_asked || json_is_string(gates->items[i], gate);
    }
    return is_asked;
}

static bool build_mutants(struct grade *grade, struct event_summary *counts)
{
    const struct grading *grading = grade->grading;
    struct json_value *plan = json_new(grading->arena, JSON_OBJECT);
    json_put_literal(grading->arena, plan, "modules_per_part", json_integer(grading->arena, MODULES_PER_PART));
    const struct stage stage = {"mutants", "tree", plan, grade->sim.words, grade->sim.count};
    const struct stage_parts parts = {grade->mutant_modules, MODULES_PER_PART, grading->options.uncached ? 1 : PARTS_AT_ONCE};
    return stage_run_parts(grading, &stage, parts, counts);
}

static bool run_later(struct grade *grade, const struct json_value *gates, struct json_value *plan)
{
    const struct grading *grading = grade->grading;
    const struct stage stage = {"later", "tree", plan, grade->sim.words, grade->sim.count};
    struct event_summary counts = {.platforms = NULL};
    if (is_asked(gates, "mutants") && !build_mutants(grade, &counts)) {
        return false;
    }
    if (!stage_run(grading, &stage, &grade->answers[STAGE_LATER])) {
        return false;
    }
    stage_parts_add(grading->arena, &grade->answers[STAGE_LATER].events, &counts);
    return true;
}

bool later_run(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    bool is_built = grade->is_loaded && grade_all_passed(grade, built, BUILT_COUNT);
    grade->is_later_done = true;
    if (!prepare(grade, is_built)) {
        return false;
    }
    struct json_value *gates = gates_due(grade, is_built);
    struct json_value *plan = common_plan(grade, gates);
    struct json_value *witness = witness_choice_plan(grade);
    json_put_literal(grading->arena, witness, "head", json_boolean(grading->arena, is_built));
    json_put_literal(grading->arena, plan, "witness", witness);
    return gates->count == 0 || run_later(grade, gates, plan);
}

static bool write_witness_tree(struct grade *grade, const struct planned_modules *modules)
{
    const struct grading *grading = grade->grading;
    const char *tree = grade->witness.tree.name;
    return inputs_write(grading, &grade->witness.tree) && copy_input(grading, tree, "witness-tests.plan.json", grade->witness.tests_plan) &&
           copy_input(grading, tree, "mutants.json", witness_choice_head(grade)) &&
           (modules->count == 0 || packages_write_mutants(grading, tree, modules, &grade->witness.package));
}

static bool stop_head(const struct grading *grading)
{
    size_t left = 0;
    return tree_daemon_stop(grading, "tree", &left) && tree_daemon_require_stopped(grading, "tree", left);
}

bool later_run_witness(struct grade *grade, bool with_tests)
{
    const struct grading *grading = grade->grading;
    struct json_value *gates = json_new(grading->arena, JSON_ARRAY);
    struct json_value *witness = witness_choice_plan(grade);
    struct planned_modules modules = {NULL, 0};
    if (grade_wants(grade, "mutants-witness") && !witness_choice_modules(grade, &modules)) {
        return false;
    }
    ask(grade, gates, "witness-tests", with_tests);
    ask(grade, gates, "mutants-witness", true);
    json_set_literal(grading->arena, witness, "layout", grade->layout);
    json_put_literal(grading->arena, witness, "head", json_boolean(grading->arena, witness_choice_head(grade) != NULL));
    struct json_value *plan = common_plan(grade, gates);
    json_put_literal(grading->arena, plan, "witness", witness);
    const struct stage stage = {"witness", grade->witness.tree.name, plan, NULL, 0};
    return write_witness_tree(grade, &modules) && stop_head(grading) &&
           toolchain_require_verified(grading, stage.tree) && stage_run(grading, &stage, &grade->answers[STAGE_WITNESS]);
}
