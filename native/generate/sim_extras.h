#ifndef RIGOR_SIM_EXTRAS_H
#define RIGOR_SIM_EXTRAS_H

#include "pyaccess.h"

struct sim_stats {
    struct json_value **shards;
    size_t count;
};

bool sim_extras_merge(struct pyaccess access, const struct sim_stats *stats, struct json_value *merged);
bool sim_sort_failures(struct pyaccess access, struct json_value *failures);

#endif
