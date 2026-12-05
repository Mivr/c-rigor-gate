#include "witness_choice.h"

#include "directory.h"
#include "file_io.h"
#include "judgement.h"
#include "mutants_witness.h"
#include "planner.h"
#include "witness_files.h"
#include "witness_judge.h"
#include "json_write.h"

static bool write_document(const struct grading *grading, const char *path, const struct json_value *document)
{
    struct text bytes;
    return json_canonical_bytes(grading->arena, document, &bytes, grading->failure) &&
           file_write_atomic(grading->arena, path, bytes, grading->failure);
}

static const struct text *product_sha256(const struct assembled_tree *tree)
{
    const struct json_value *last = tree->findings->items[tree->findings->count - 1];
    return &json_get_literal(last, "sha256")->string;
}

bool witness_choice_open(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    struct arena *arena = grading->arena;
    struct witness_choice *choice = &grade->witness;
    struct json_value *plan = json_new(arena, JSON_OBJECT);
    choice->tests_plan = grading_path(grading, "judges/witness-tests.plan.json");
    json_put_literal(arena, plan, "layout", grade->layout);
    json_put_literal(arena, plan, "manifest_sha256", choice->is_assembled ? json_string(arena, *product_sha256(&choice->tree)) : json_new(arena, JSON_NULL));
    json_put_literal(arena, plan, "equals_head", json_boolean(arena, choice->equals_head));
    return write_document(grading, choice->tests_plan, plan);
}

static bool write_mutants_plan(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    struct arena *arena = grading->arena;
    struct json_value *plan = witness_choice_plan(grade);
    struct json_value *tier = json_new(arena, JSON_OBJECT);
    if (!text_is(grading->options.tier, "nightly")) {
        json_put_text(arena, tier, "tier", grading->options.tier);
    }
    json_set_literal(arena, plan, "layout", grade->layout);
    json_put_literal(arena, plan, "tier", tier);
    grade->witness.mutants_plan = grading_path(grading, "judges/mutants-witness.plan.json");
    return write_document(grading, grade->witness.mutants_plan, plan);
}

static bool choose_judged(struct grade *grade, bool *must_build)
{
    const struct grading *grading = grade->grading;
    struct planner planner;
    planner_open(grading, "witness-tests", &planner);
    planner_give_common(grading, &planner);
    planner_give(&planner, "plan", grade->witness.tests_plan);
    if (!witness_judge_scope(&planner.context, &grade->witness.judged)) {
        return failure_raise(grading->failure, planner.problem.kind, planner.problem.message);
    }
    *must_build = grade->witness.judged.count > 0 && result_passes(&planner.result);
    return true;
}

static bool both_modes_built(const struct grade *grade)
{
    const struct json_value *clean = json_get_literal(grade->answers[STAGE_FIRST].document, "clean");
    return clean != NULL && clean->kind == JSON_ARRAY && clean->count == 2;
}

static bool assemble_witness(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    struct witness_choice *choice = &grade->witness;
    struct tree_overlay overlay;
    choice->tree.name = "tree-witness";
    if (!witness_files_overlay(grading, &grade->head, &choice->judged, &overlay) || !assemble_tree(grading, &overlay, &choice->tree) ||
        !untouched_record(grading, &choice->tree, &grade->files[1])) {
        return false;
    }
    choice->is_assembled = true;
    choice->equals_head = text_equal(*product_sha256(&choice->tree), *product_sha256(&grade->head)) && both_modes_built(grade);
    const struct witness_trees trees = {&grade->head, &choice->tree};
    return witness_files_same(grading, &trees, &choice->judged, &choice->same) && witness_choice_open(grade);
}

bool witness_choice_make(struct grade *grade)
{
    bool must_build = false;
    return choose_judged(grade, &must_build) && (!must_build || assemble_witness(grade)) && write_mutants_plan(grade);
}

struct json_value *witness_choice_plan(const struct grade *grade)
{
    struct arena *arena = grade->grading->arena;
    struct json_value *plan = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, plan, "judged", text_set_json(arena, &grade->witness.judged));
    json_put_literal(arena, plan, "same", text_set_json(arena, &grade->witness.same));
    json_put_literal(arena, plan, "equals_head", json_boolean(arena, grade->witness.equals_head));
    json_put_literal(arena, plan, "layout", json_new(arena, JSON_NULL));
    return plan;
}

const char *witness_choice_head(const struct grade *grade)
{
    const struct grading *grading = grade->grading;
    const struct json_value *where = stage_answer_about(&grade->answers[STAGE_LATER], "judged", "mutants");
    if (grading_status(grading, "mutants") == GATE_NOT_RUN || where == NULL) {
        return NULL;
    }
    const char *directory = directory_join(grading->arena, grading_path(grading, "tree"), where->string);
    return directory_join(grading->arena, directory, text_of("result.json"));
}

bool witness_choice_modules(struct grade *grade, struct planned_modules *modules)
{
    const struct grading *grading = grade->grading;
    struct planner planner;
    planner_open(grading, "mutants-witness", &planner);
    planner_give_common(grading, &planner);
    planner_give(&planner, "plan", grade->witness.mutants_plan);
    planner_give(&planner, "head", witness_choice_head(grade));
    return mutants_witness_planned(&planner.context, modules) ||
           failure_raise(grading->failure, planner.problem.kind, planner.problem.message);
}
