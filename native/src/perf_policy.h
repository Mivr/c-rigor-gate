#ifndef RIGOR_PERF_POLICY_H
#define RIGOR_PERF_POLICY_H

#include "perf_bundle.h"

struct perf_target {
    struct text name;
    struct text module;
    struct text cost_class;
    struct text label;
    const struct json_value *declared;
    const struct perf_bundle_target *bundled;
};

struct perf_targets {
    struct perf_target *items;
    size_t count;
};

struct perf_policy_source {
    const char *policy;
    size_t policy_frames;
    const struct perf_bundle *bundle;
};

bool perf_policy_load(struct judge_context *context, const struct perf_policy_source *source, struct perf_targets *targets);

#endif
