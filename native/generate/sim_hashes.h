#ifndef RIGOR_SIM_HASHES_H
#define RIGOR_SIM_HASHES_H

#include "failure.h"
#include "json.h"

struct sim_hash_row {
    struct text index;
    struct text seed;
    struct text trace;
    struct text state;
    size_t order;
};

struct sim_hashes {
    struct sim_hash_row *rows;
    size_t count;
    size_t capacity;
};

bool sim_hashes_parse(struct arena *arena, struct text input, struct sim_hashes *hashes, struct failure *failure);
void sim_hashes_settle(struct sim_hashes *hashes);
size_t sim_hashes_distinct_traces(struct arena *arena, const struct sim_hashes *hashes);
const struct sim_hash_row *sim_hashes_find(const struct sim_hashes *hashes, struct text index);
struct text sim_hashes_text(struct arena *arena, const struct sim_hashes *hashes);

#endif
