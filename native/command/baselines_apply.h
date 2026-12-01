#ifndef RIGOR_BASELINES_APPLY_H
#define RIGOR_BASELINES_APPLY_H

#include "judge.h"

struct baseline_grade {
    const char *baselines;
    const char *approvals;
    const char *resolved;
    struct text product;
    struct text head;
};

bool baselines_apply(struct judge_context *context, const struct baseline_grade *grade, struct gate_result *result);

#endif
