#ifndef RIGOR_MODES_JUDGE_H
#define RIGOR_MODES_JUDGE_H

#include "judge.h"

struct modes_sides {
    const char *release;
    const char *other;
    const char *other_mode;
};

struct modes_counts {
    size_t targets;
    size_t units;
};

bool modes_judge(struct judge_context *context);
bool modes_compare(struct judge_context *context, const struct modes_sides *sides, struct modes_counts *counts);

#endif
