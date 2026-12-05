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
