#ifndef RIGOR_STAGE_PARTS_H
#define RIGOR_STAGE_PARTS_H

#include "stage.h"

struct stage_parts {
    size_t items;
    size_t per_part;
    size_t at_once;
};

bool stage_run_parts(const struct grading *grading, const struct stage *stage, struct stage_parts parts, struct event_summary *total);
void stage_parts_add(struct arena *arena, struct event_summary *into, const struct event_summary *from);

#endif
