#ifndef RIGOR_ENCODE_ERROR_H
#define RIGOR_ENCODE_ERROR_H

#include "arena.h"
#include "failure.h"

struct codec {
    const char *name;
    unsigned long limit;
};

bool encode_error_refuse(struct arena *arena, struct codec codec, struct text contents, struct failure *failure);

#endif
