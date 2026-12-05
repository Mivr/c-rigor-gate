#ifndef RIGOR_CHILD_H
#define RIGOR_CHILD_H

#include "failure.h"
#include "text_set.h"

struct child_call {
    const struct text *arguments;
    size_t count;
    size_t native_from;
    const char *const *environment;
    const struct text *input;
    int timeout_seconds;
    const char *watched;
    int quiet_seconds;
};

struct child_result {
    int code;
    struct text output;
    struct text errors;
};

void child_seal_descriptors(void);
bool child_run_or_refuse(struct arena *arena, const struct child_call *call, struct child_result *result, struct failure *failure);

#endif
