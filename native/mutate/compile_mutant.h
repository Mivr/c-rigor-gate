#ifndef RIGOR_COMPILE_MUTANT_H
#define RIGOR_COMPILE_MUTANT_H

#include "json.h"
#include "work.h"

struct compilation {
    const struct list *command;
    bool strict;
    struct text data;
    const char *mutated_source;
    const char *object;
    const char *record;
};

bool compile_mutant(struct work work, const struct json_value *spec, const struct compilation *compilation);

#endif
