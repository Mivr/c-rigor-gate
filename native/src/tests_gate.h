#ifndef RIGOR_TESTS_GATE_H
#define RIGOR_TESTS_GATE_H

#include "approvals.h"
#include "results.h"
#include "text_set.h"

struct tests_inputs {
    const struct text_set *expected;
    const struct text_set *previous;
    const struct results_files *files;
    const struct approval_set *approvals;
    bool presence_only;
};

bool tests_gate_judge(struct judge_context *context, const struct tests_inputs *inputs);
bool tests_gate_load_approvals(struct judge_context *context, struct approval_set *approvals);
bool tests_gate_presence_only(struct judge_context *context, size_t extra_frames, bool *presence_only);

#endif
