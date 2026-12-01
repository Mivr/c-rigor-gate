#ifndef RIGOR_PYRATIO_H
#define RIGOR_PYRATIO_H

#include "arena.h"
#include "text.h"

struct pyratio {
    double fraction;
    int exponent;
};

struct pyratio pyratio_of(struct arena *arena, struct text dividend, struct text divisor);

#endif
