#ifndef RIGOR_FAILURE_H
#define RIGOR_FAILURE_H

#include "text.h"

struct failure {
    bool raised;
    const char *kind;
    struct text message;
};

void failure_clear(struct failure *failure);
bool failure_raise(struct failure *failure, const char *kind, struct text message);
bool failure_is_value_error(const struct failure *failure);

#endif
