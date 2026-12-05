#ifndef RIGOR_ROLE_JUDGE_H
#define RIGOR_ROLE_JUDGE_H

#include "judge.h"

bool role_judge_role(struct judge_context *context, size_t extra_frames, struct text *role);
bool role_judge_not_applicable(struct judge_context *context, size_t extra_frames, bool *not_applicable);

#endif
