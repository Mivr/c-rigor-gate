#ifndef RIGOR_BUNDLE_SNAPSHOT_H
#define RIGOR_BUNDLE_SNAPSHOT_H

#include "verdict_copy.h"
#include "witness_bundle.h"

struct perf_expected {
    struct text product;
    struct text_set listed;
};

bool bundle_snapshot_witness(struct judge_context *context, struct copied_file place, struct witness_bundle *bundle, struct json_value **digest);
bool bundle_snapshot_perf(struct judge_context *context, struct copied_file place, const struct perf_expected *expected, struct json_value **digest);
bool bundle_snapshot_oracle(struct judge_context *context, struct copied_file place, struct text product, struct json_value **digest);

#endif
