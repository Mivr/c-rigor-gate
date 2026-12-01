#ifndef RIGOR_MUTANTS_TABLE_H
#define RIGOR_MUTANTS_TABLE_H

#include "judge.h"
#include "mutants_plan.h"

bool mutants_table_read(struct judge_context *context, const char *path, struct planned_modules *modules);
struct text_set mutants_table_packages(struct arena *arena, const struct planned_modules *modules);

#endif
