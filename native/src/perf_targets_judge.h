#ifndef RIGOR_PERF_TARGETS_JUDGE_H
#define RIGOR_PERF_TARGETS_JUDGE_H

#include "judge.h"
#include "perf_policy.h"

bool perf_targets_of(struct judge_context *context, struct perf_bundle *bundle, struct perf_targets *targets);
bool perf_targets_judge(struct judge_context *context);

#endif
