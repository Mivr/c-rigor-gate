#ifndef RIGOR_FUZZ_JUDGE_H
#define RIGOR_FUZZ_JUDGE_H

#include "judge.h"

struct fuzz_inputs {
    const char *policy;
    const char *facts;
    const char *results;
    const char *applicability;
    const char *regressions;
    const char *product_cell;
    const char *product_root;
    const char *architecture;
};

bool fuzz_report(struct judge_context *context, const struct fuzz_inputs *inputs);
bool fuzz_judge(struct judge_context *context);

#endif
