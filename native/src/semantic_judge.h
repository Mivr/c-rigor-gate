#ifndef RIGOR_SEMANTIC_JUDGE_H
#define RIGOR_SEMANTIC_JUDGE_H

#include "facts_inputs.h"
#include "judge.h"

bool semantic_judge(struct judge_context *context);
bool semantic_decide(struct judge_context *context, const struct facts_inputs *inputs);

#endif
