#ifndef RIGOR_SCAN_LOGICAL_TEXT_H
#define RIGOR_SCAN_LOGICAL_TEXT_H

#include "work.h"

struct logical_text {
    struct text characters;
    struct list line_starts;
};

struct logical_text logical_text_of(struct arena *arena, struct text source);

#endif
