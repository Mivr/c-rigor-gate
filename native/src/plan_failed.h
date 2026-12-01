#ifndef RIGOR_PLAN_FAILED_H
#define RIGOR_PLAN_FAILED_H

#include "judge.h"

struct plan_rules {
    const char *not_run;
    const char *build_failed;
};

bool plan_failed_findings(struct judge_context *context, const struct json_value *plan, const struct plan_rules *rules);

#endif
