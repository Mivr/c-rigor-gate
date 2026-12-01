#ifndef RIGOR_MUTANTS_CHOOSE_H
#define RIGOR_MUTANTS_CHOOSE_H

#include "judge.h"
#include "mutants_plan.h"
#include "perf_policy.h"

struct plan_inputs {
    const struct layout *layout;
    const struct text_set *listed;
    const struct perf_targets *targets;
};

bool mutants_choose(struct judge_context *context, const struct plan_inputs *inputs, struct planned_modules *modules);
struct text mutants_target_label(struct arena *arena, struct text label);

#endif
