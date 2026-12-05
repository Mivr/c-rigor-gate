#ifndef RIGOR_MANIFEST_H
#define RIGOR_MANIFEST_H

#include "failure.h"
#include "json.h"

struct manifest {
    struct text gate;
    struct json_value *inputs;
};

struct manifest_source {
    struct text bytes;
    const char *root;
};

bool manifest_parse(struct arena *arena, struct manifest_source source, struct manifest *manifest, struct failure *failure);

#endif
