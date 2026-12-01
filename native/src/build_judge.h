#ifndef RIGOR_BUILD_JUDGE_H
#define RIGOR_BUILD_JUDGE_H

#include "judge.h"

bool build_judge(struct judge_context *context);
bool build_judge_status(struct judge_context *context, const struct json_value *status);
bool build_mode_findings(struct judge_context *context, const char *mode, const struct json_value *entry, size_t *found);

#endif
