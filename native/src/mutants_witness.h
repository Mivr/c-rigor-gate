#ifndef RIGOR_MUTANTS_WITNESS_H
#define RIGOR_MUTANTS_WITNESS_H

#include "mutants_judge.h"

struct witness_plan {
    struct module_plan base;
    const struct json_value *head;
    struct text_set listed;
    struct json_value *judged;
};

bool witness_renamed(struct judge_context *context, const struct json_value *item, struct json_value *findings);
bool witness_redacted(struct judge_context *context, const struct json_value *summary, struct json_value **redacted);
bool witness_same(struct witness_plan *plan, struct text_set *same);
bool witness_compare_head(struct witness_plan *plan);
bool mutants_witness_judge(struct judge_context *context);
bool mutants_witness_planned(struct judge_context *context, struct planned_modules *modules);
void witness_put(struct witness_plan *plan, const char *key, struct json_value *value);

#endif
