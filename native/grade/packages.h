#ifndef RIGOR_PACKAGES_H
#define RIGOR_PACKAGES_H

#include "grading.h"
#include "mutants_plan.h"
#include "oracle.h"
#include "perf_policy.h"

struct package_files {
    const struct grading *grading;
    const char *tree;
    const char *name;
};

bool packages_write_file(const struct package_files *package, const char *name, struct text data);
bool packages_require_free(const struct package_files *package);
bool packages_write_perf(const struct grading *grading, const struct perf_targets *targets, const struct perf_bundle *bundle);
bool packages_write_mutants(const struct grading *grading, const char *tree, const struct planned_modules *modules, struct text *digest);
bool packages_write_oracle(const struct grading *grading, struct text replayer, const struct text_set *due);

#endif
