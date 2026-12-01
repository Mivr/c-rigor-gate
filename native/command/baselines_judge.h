#ifndef RIGOR_BASELINES_JUDGE_H
#define RIGOR_BASELINES_JUDGE_H

#include "approvals.h"
#include "baselines.h"

struct signed_version {
    const struct approval *approval;
    const struct baseline *entries;
};

struct baseline_judging {
    struct judge_context *context;
    struct json_value *out;
    struct text check;
    const struct baseline *listed;
    const struct signed_version *versions;
    size_t version_count;
    struct approval_stems *used;
};

bool baselines_judge(const struct baseline_judging *judging, const struct json_value *findings, struct json_value **counts);

#endif
