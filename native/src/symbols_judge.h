#ifndef RIGOR_SYMBOLS_JUDGE_H
#define RIGOR_SYMBOLS_JUDGE_H

#include "facts_inputs.h"
#include "judge.h"

struct symbol_lists {
    struct text_set libc;
    struct text_set android;
    bool has_android;
};

bool symbols_judge(struct judge_context *context);
bool symbols_check_policy(struct judge_context *context, const struct facts_inputs *inputs);
bool symbols_decide(struct judge_context *context, const struct facts_inputs *given, const struct symbol_lists *lists);

#endif
