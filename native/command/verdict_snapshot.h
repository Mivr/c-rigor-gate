#ifndef RIGOR_VERDICT_SNAPSHOT_H
#define RIGOR_VERDICT_SNAPSHOT_H

#include "pyaccess.h"

struct verdict_sources {
    const char *task;
    const char *product;
    const char *approvals;
    const char *allowed_signers;
    const char *human_signers;
    const char *sim_salt;
    const char *order_file;
    const char *check_classes;
    const char *baselines;
};

bool verdict_snapshot(struct pyaccess access, const char *work, struct verdict_sources *sources, struct json_value **hashes);

#endif
