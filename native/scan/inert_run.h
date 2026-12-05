#ifndef RIGOR_SCAN_INERT_RUN_H
#define RIGOR_SCAN_INERT_RUN_H

#include "text_set.h"
#include "work.h"

struct inert_plan {
    struct list command;
    struct text_set names;
    struct text_set headers;
    const char *output;
};

bool inert_run(struct work work, const struct inert_plan *plan);

#endif
