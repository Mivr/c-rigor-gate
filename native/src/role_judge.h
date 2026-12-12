#ifndef RIGOR_ROLE_JUDGE_H
#define RIGOR_ROLE_JUDGE_H

#include "judge.h"

bool role_judge_role(struct judge_context *context, struct text *role);
bool role_judge_not_applicable(struct judge_context *context, bool *not_applicable);

#endif
