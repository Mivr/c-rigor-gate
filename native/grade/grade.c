#include "grade.h"

bool grade_keep_problem(const struct grade *grade, const char *gate, struct grade_problem *problem)
{
    *problem = (struct grade_problem){gate, *grade->grading->failure};
    failure_clear(grade->grading->failure);
    return false;
}

bool grade_raise(const struct grade *grade, const struct grade_problem *problem)
{
    return failure_raise(grade->grading->failure, problem->failure.kind, problem->failure.message);
}

bool grade_wants(const struct grade *grade, const char *gate)
{
    return grade->selected.count == 0 || text_set_has(&grade->selected, text_of(gate));
}

bool grade_all_passed(const struct grade *grade, const char *const *gates, size_t count)
{
    bool passed = true;
    for (size_t i = 0; i < count; i++) {
        passed = passed && grading_passed(grade->grading, gates[i]);
    }
    return passed;
}

bool grade_needs_build(const struct grade *grade)
{
    static const char *const unbuilt[] = {"assemble", "buckfiles", "clone", "contract", "suppressions", "toolchain"};
    struct text_set built_for_none = text_set_of_literals(grade->grading->arena, unbuilt, sizeof unbuilt / sizeof unbuilt[0]);
    return grade->selected.count == 0 || !text_set_is_subset(&grade->selected, &built_for_none);
}

void grade_put_selection(const struct grade *grade, struct json_value *plan)
{
    if (grade->selected.count > 0) {
        json_put_literal(grade->grading->arena, plan, "only", text_set_json(grade->grading->arena, &grade->selected));
    }
}
