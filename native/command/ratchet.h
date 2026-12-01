#ifndef RIGOR_RATCHET_H
#define RIGOR_RATCHET_H

#include "approvals.h"
#include "ratchet_keys.h"

struct ratchet_table {
    struct ratchet_leaf *items;
    struct text *texts;
    size_t count;
};

struct ratchet_tables {
    struct ratchet_table spec;
    struct ratchet_table before;
    struct ratchet_table after;
};

void ratchet_tables_build(struct arena *arena, const struct ratchet_leaves *spec, const struct ratchet_leaves *values, struct ratchet_tables *tables);
bool ratchet_judge(struct judge_context *context, const struct ratchet_tables *tables, struct text scope_file, const struct approval_set *approvals);

#endif
