#ifndef RIGOR_MUTANTS_JUDGE_H
#define RIGOR_MUTANTS_JUDGE_H

#include "judge.h"
#include "mutants_choose.h"

struct module_plan {
    struct judge_context *context;
    const struct json_value *document;
    struct json_value *tier_keys;
    struct planned_modules modules;
};

struct label_filter {
    const struct json_value *container;
    struct text_set strings;
};

bool mutants_open_plan(struct judge_context *context, struct module_plan *plan);
bool mutants_plan_layout(struct module_plan *plan, struct layout *layout);
bool mutants_listed(struct judge_context *context, size_t extra_frames, struct text_set *listed);
bool mutants_put_tier(struct module_plan *plan);
bool mutants_check_built(struct module_plan *plan);
bool mutants_finish(struct module_plan *plan);
struct json_value *mutants_target_map(struct arena *arena, const struct planned_modules *modules);
struct label_filter label_filter_of(struct arena *arena, const struct json_value *container);
bool label_filter_has(struct pyaccess access, const struct label_filter *filter, struct text label, bool *found);
bool mutants_judge(struct judge_context *context);
bool mutants_planned(struct judge_context *context, struct planned_modules *modules);

#endif
