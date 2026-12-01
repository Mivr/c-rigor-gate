#ifndef RIGOR_WITNESS_BUNDLE_H
#define RIGOR_WITNESS_BUNDLE_H

#include "perf_bundle.h"

struct witness_bundle {
    struct text product;
    struct text_set modules;
    struct bundle_files files;
    struct text manifest;
};

bool witness_bundle_load(struct judge_context *context, struct bundle_source source, struct witness_bundle *bundle);

#endif
