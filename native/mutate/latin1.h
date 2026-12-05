#ifndef RIGOR_LATIN1_H
#define RIGOR_LATIN1_H

#include "work.h"

struct text latin1_decode(struct arena *arena, struct text bytes);
bool latin1_encode(struct work work, struct text value, struct text *bytes);

#endif
