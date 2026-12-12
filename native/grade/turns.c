#include "turns.h"

#include "directory.h"
#include "file_io.h"
#include "judgement.h"
#include "later.h"
#include "left_to_judge.h"
#include "planner.h"
#include "product_files.h"
#include "witness_choice.h"

#include <string.h>

enum { NEEDS_CAPACITY = 4 };

struct gate_rule {
    const char *gate;
    enum grade_stage stage;
    bool may_be_absent;
    const char *needs[NEEDS_CAPACITY];
};

const char turns_any_staged_gate[] = "";

static const char *const early_gates[EARLY_COUNT] = {"clone", "assemble", "toolchain"};

static const struct gate_rule rules[] = {
    {"contract", STAGE_FIRST, false, {NULL}},
    {"suppressions", STAGE_FIRST, false, {NULL}},
    {"buckfiles", STAGE_FIRST, false, {"assemble"}},
    {"semantic-suppressions", STAGE_FIRST, true, {"toolchain", "assemble"}},
    {"symbols", STAGE_FIRST, true, {"toolchain", "assemble"}},
    {"layering", STAGE_FIRST, true, {"toolchain", "assemble"}},
    {"decoupling", STAGE_FIRST, true, {"toolchain", "assemble", "buckfiles"}},
    {"build", STAGE_FIRST, false, {"toolchain", "assemble"}},
    {"structure", STAGE_MODES, false, {"toolchain", "assemble", "build"}},
    {"mode-divergence", STAGE_MODES, false, {"toolchain", "assemble", "build"}},
    {"applicability", STAGE_MODES, true, {NULL}},
    {"catalog", STAGE_MODES, false, {"toolchain", "assemble", "build"}},
    {"tests-release", STAGE_FIRST, true, {NULL}},
    {"tests-san", STAGE_FIRST, true, {NULL}},
    {"tests-msan", STAGE_MODES, true, {"toolchain"}},
    {"tests-tsan", STAGE_MODES, true, {"toolchain"}},
    {"tests-stub", STAGE_FIRST, false, {NULL}},
    {"fuzz", STAGE_LATER, true, {NULL}},
    {"sim", STAGE_LATER, true, {NULL}},
    {"oracle", STAGE_LATER, true, {NULL}},
    {"perf", STAGE_LATER, true, {NULL}},
    {"mutants", STAGE_LATER, true, {NULL}},
    {"witness-tests", STAGE_LATER, false, {"toolchain", "assemble", "buckfiles"}},
    {"mutants-witness", STAGE_LATER, false, {"toolchain", "witness-tests"}},
};

static const struct gate_rule *rule_of(const char *gate)
{
    const struct gate_rule *found = NULL;
    for (size_t i = 0; i < sizeof rules / sizeof rules[0]; i++) {
        found = strcmp(rules[i].gate, gate) == 0 ? &rules[i] : found;
    }
    return found;
}

static bool is_unconfigured(const struct grade *grade, const char *gate)
{
    const char *file = strcmp(gate, "layering") == 0 ? "architecture.toml" : strcmp(gate, "decoupling") == 0 ? "decoupling.toml" : NULL;
    return file != NULL && product_files_find(grade->grading, file) == NULL;
}

static bool is_due(const struct grade *grade, const struct gate_rule *rule)
{
    bool is_due = strcmp(rule->gate, "applicability") != 0 || grading_status(grade->grading, "structure") != GATE_NOT_RUN;
    for (size_t i = 0; i < NEEDS_CAPACITY && rule->needs[i] != NULL; i++) {
        is_due = is_due && grading_passed(grade->grading, rule->needs[i]);
    }
    return is_due || is_unconfigured(grade, rule->gate);
}

static bool judge_here(const struct grade *grade, const char *gate, struct gate_result *result)
{
    struct planner planner;
    planner_open(grade->grading, gate, &planner);
    planner_give_common(grade->grading, &planner);
    planner_give(&planner, "product", grade->grading->sources.product);
    return planner_judge(grade->grading, &planner, result);
}

static bool needs_no_tree(const char *gate)
{
    return strcmp(gate, "contract") == 0 || strcmp(gate, "suppressions") == 0;
}

static bool keep_table(struct grade *grade, const struct judgement *judgement)
{
    const struct grading *grading = grade->grading;
    const char *path = grading_path(grading, "applicability.json");
    struct text table;
    if (!file_read(grading->arena, directory_join(grading->arena, judgement->directory, text_of("table")), &table, grading->failure) ||
        !file_write_atomic(grading->arena, path, table, grading->failure)) {
        return false;
    }
    grade->has_table = true;
    json_put_literal(grading->arena, judgement->result.metadata, "table", json_literal(grading->arena, path));
    return true;
}

static void put_package(const struct grade *grade, struct text digest, const struct judgement *judgement)
{
    if (digest.length > 0) {
        json_put_text(grade->grading->arena, judgement->result.metadata, "package_sha256", digest);
    }
}

static bool complete(struct grade *grade, const char *gate, const struct judgement *judgement)
{
    if (strcmp(gate, "applicability") == 0) {
        return keep_table(grade, judgement);
    }
    put_package(grade, strcmp(gate, "mutants") == 0 ? grade->mutants_package : text_of(""), judgement);
    put_package(grade, strcmp(gate, "mutants-witness") == 0 ? grade->witness.package : text_of(""), judgement);
    return true;
}

static bool read_from(struct grade *grade, const struct gate_rule *rule, enum grade_stage stage, struct judgement *judgement)
{
    const struct stage_answer *answer = &grade->answers[stage];
    judgement->was_run = false;
    if (!judgement_is_there(answer, rule->gate)) {
        return rule->may_be_absent || grading_refuse(grade->grading, "Buck2 did not judge ", text_of(rule->gate));
    }
    return judgement_read(grade->grading, answer, rule->gate, judgement) &&
           (!judgement->was_run ||
            (left_to_judge_confirm(grade->grading, rule->gate, &judgement->result) && complete(grade, rule->gate, judgement)));
}

static bool refuse_layout(const struct grade *grade)
{
    const struct json_value *broken = json_get_literal(grade->answers[STAGE_FIRST].document, "broken");
    bool is_named = broken != NULL && broken->kind == JSON_OBJECT && broken->count > 0 && broken->members[0].value->kind == JSON_STRING;
    return grading_refuse(grade->grading, "buck2 uquery failed: ", is_named ? broken->members[0].value->string : text_of("no layout"));
}

static bool build_witness_tests(struct grade *grade, enum grade_stage *stage)
{
    bool is_elsewhere = grade->witness.is_assembled && !grade->witness.equals_head;
    if (grade->witness_problem.gate != NULL) {
        return grade_raise(grade, &grade->witness_problem);
    }
    if (grade->layout == NULL) {
        return refuse_layout(grade);
    }
    *stage = is_elsewhere ? STAGE_WITNESS : STAGE_LATER;
    return !is_elsewhere || later_run_witness(grade, true);
}

static bool build_witness_mutants(struct grade *grade, enum grade_stage *stage)
{
    struct planned_modules modules = {NULL, 0};
    bool is_built = grade->answers[STAGE_WITNESS].document != NULL;
    if (!is_built && grade->witness.is_assembled && !witness_choice_modules(grade, &modules)) {
        return false;
    }
    *stage = is_built || modules.count > 0 ? STAGE_WITNESS : STAGE_LATER;
    return modules.count == 0 || later_run_witness(grade, false);
}

static bool find_stage(struct grade *grade, const struct gate_rule *rule, enum grade_stage *stage)
{
    *stage = rule->stage;
    if (strcmp(rule->gate, "witness-tests") == 0) {
        return build_witness_tests(grade, stage);
    }
    return strcmp(rule->gate, "mutants-witness") != 0 || build_witness_mutants(grade, stage);
}

static bool run_modes(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    struct json_value *plan = json_new(grading->arena, JSON_OBJECT);
    const struct stage stage = {"modes", "tree", plan, grade->sim.words, grade->sim.count};
    grade->is_modes_done = true;
    json_put_literal(grading->arena, plan, "build", json_boolean(grading->arena, true));
    grade_put_selection(grade, plan);
    return !grading_passed(grading, "build") || stage_run(grading, &stage, &grade->answers[STAGE_MODES]);
}

static bool take_staged(struct grade *grade, const struct gate_rule *rule, struct judgement *judgement)
{
    enum grade_stage stage = rule->stage;
    judgement->was_run = false;
    if ((rule->stage == STAGE_MODES && !grade->is_modes_done && !run_modes(grade)) ||
        (rule->stage == STAGE_LATER && !grade->is_later_done && !later_run(grade))) {
        return false;
    }
    return !is_due(grade, rule) || (find_stage(grade, rule, &stage) && read_from(grade, rule, stage, judgement));
}

static bool take_early(const struct grade *grade, size_t index, bool *was_run, struct gate_result *result)
{
    *was_run = grade->is_early_done[index];
    *result = grade->early[index];
    return true;
}

static bool take_problem(const struct grade *grade, const char *gate, bool *was_run, struct gate_result *result)
{
    bool is_here = strcmp(grade->problem.gate, gate) != 0 && strcmp(grade->problem.gate, turns_any_staged_gate) != 0 && needs_no_tree(gate);
    *was_run = is_here;
    return is_here ? judge_here(grade, gate, result) : grade_raise(grade, &grade->problem);
}

bool turns_take(struct grade *grade, const char *gate, bool *was_run, struct gate_result *result)
{
    const struct gate_rule *rule = rule_of(gate);
    struct judgement judgement;
    for (size_t i = 0; i < EARLY_COUNT; i++) {
        bool is_stopped = grade->problem.gate != NULL && strcmp(grade->problem.gate, gate) == 0;
        if (strcmp(gate, early_gates[i]) == 0 && !is_stopped) {
            return take_early(grade, i, was_run, result);
        }
    }
    if (grade->problem.gate != NULL) {
        return take_problem(grade, gate, was_run, result);
    }
    if (rule == NULL) {
        return grading_refuse(grade->grading, "the gate order names an unknown gate: ", text_of(gate));
    }
    bool is_taken = take_staged(grade, rule, &judgement);
    *was_run = judgement.was_run;
    *result = judgement.result;
    return is_taken;
}
