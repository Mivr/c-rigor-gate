#ifndef RIGOR_JUDGE_OPTIONAL_H
#define RIGOR_JUDGE_OPTIONAL_H

#include "judge.h"

const char *judge_optional_path(struct judge_context *context, const char *role);
bool judge_plan_key(struct judge_context *context, const struct json_value *plan, const char *key, const struct json_value **value);

#endif
