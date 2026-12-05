#ifndef RIGOR_CONTRACT_TASK_H
#define RIGOR_CONTRACT_TASK_H

#include "globs.h"
#include "json.h"

struct glob_list {
    struct glob *globs;
    size_t count;
};

struct contract_task {
    struct text contract_id;
    struct glob_list allowed;
    struct glob_list protected_globs;
    struct json_value *max_files;
    struct text role;
};

bool contract_task_load(struct arena *arena, const struct json_value *table, struct contract_task *task,
                        struct failure *failure);

#endif
