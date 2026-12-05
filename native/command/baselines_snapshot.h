#ifndef RIGOR_BASELINES_SNAPSHOT_H
#define RIGOR_BASELINES_SNAPSHOT_H

#include "baselines.h"

struct baseline_version {
    struct text digest;
    struct baseline entries;
};

struct baseline_versions {
    bool present;
    struct baseline listed;
    struct baseline_version *items;
    size_t count;
};

bool baselines_snapshot(struct pyaccess access, const char *product_directory, const char *destination, struct text *digest);
bool baselines_load(struct pyaccess access, const char *directory, struct text check, struct baseline_versions *versions);

#endif
