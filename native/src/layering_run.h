#ifndef RIGOR_LAYERING_RUN_H
#define RIGOR_LAYERING_RUN_H

#include "judge.h"
#include "layering.h"
#include "third_party.h"

struct layering_run {
    struct judge_context *context;
    const struct architecture *architecture;
    struct facts_list modules;
    const struct facts **governed;
    struct text *layer_of;
    size_t governed_count;
};

void layering_stale_findings(const struct layering_run *run);
void layering_os_findings(const struct layering_run *run, const struct facts *module, struct text layer);
void layering_edge_findings(const struct layering_run *run, size_t source, size_t target);

#endif
