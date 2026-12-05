#ifndef RIGOR_WITNESS_SCOPE_H
#define RIGOR_WITNESS_SCOPE_H

#include "contract_task.h"
#include "judge.h"
#include "mutants_plan.h"

struct impl_entry {
    struct text label;
    struct glob_list globs;
};

struct impl_map {
    struct impl_entry *items;
    size_t count;
};

struct scope_inputs {
    struct text role;
    const struct text_set *changed;
    const struct layout *layout;
    const struct impl_map *map;
    const struct text_set *judged;
};

struct surface {
    struct text_set modules;
    bool *touched;
    struct test_index index;
};

bool witness_impl_map(struct judge_context *context, const struct json_value *document, struct impl_map *map);
const struct impl_entry *witness_impl_find(const struct impl_map *map, struct text label);
bool witness_impl_missing(struct judge_context *context, const struct impl_map *map, const struct text_set *judged);
bool witness_scope(struct judge_context *context, const struct scope_inputs *inputs, struct text_set *scope);
bool witness_surface(struct judge_context *context, const struct scope_inputs *inputs, struct surface *surface);

#endif
