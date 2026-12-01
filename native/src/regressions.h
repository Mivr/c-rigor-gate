#ifndef RIGOR_REGRESSIONS_H
#define RIGOR_REGRESSIONS_H

#include "judge.h"
#include "text_set.h"

struct regression_rules {
    const char *gate;
    const char *pattern;
    const char *object;
    const char *entry;
};

struct regression {
    struct text label;
    struct text_set values;
};

struct regressions {
    struct regression *items;
    size_t count;
};

bool regressions_load(struct judge_context *context, const char *path, const struct regression_rules *rules, struct regressions *found);

#endif
