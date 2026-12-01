#ifndef RIGOR_ENTROPY_H
#define RIGOR_ENTROPY_H

#include "text.h"

double entropy_floor(size_t length, bool hex);
double entropy_shannon(struct text token);
bool entropy_looks_random(struct text token);

#endif
