#ifndef RIGOR_APPLICABILITY_TABLE_H
#define RIGOR_APPLICABILITY_TABLE_H

#include "judge.h"
#include "text_set.h"

bool applicability_table_load(struct judge_context *context, const char *path, const struct json_value **modules);
struct text_set applicability_with_technique(struct arena *arena, const struct json_value *modules, const char *technique);
struct text_set applicability_with_profiles(struct arena *arena, const struct json_value *modules, const struct text_set *names);

#endif
