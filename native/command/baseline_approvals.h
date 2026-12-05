#ifndef RIGOR_BASELINE_APPROVALS_H
#define RIGOR_BASELINE_APPROVALS_H

#include "baselines.h"

struct named_version {
    struct text digest;
    struct text stem;
};

struct named_versions {
    struct named_version *items;
    size_t count;
};

bool baseline_approvals_versions(struct pyaccess access, const char *directory, struct text prefix, struct named_versions *named);
bool baseline_approvals_conflict(const struct named_versions *named);

#endif
