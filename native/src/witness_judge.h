#ifndef RIGOR_WITNESS_JUDGE_H
#define RIGOR_WITNESS_JUDGE_H

#include "judge.h"
#include "text_set.h"

bool witness_judge(struct judge_context *context);
bool witness_judge_scope(struct judge_context *context, struct text_set *judged);

#endif
