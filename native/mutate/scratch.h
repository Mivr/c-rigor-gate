#ifndef RIGOR_SCRATCH_H
#define RIGOR_SCRATCH_H

#include "work.h"

bool scratch_open(struct work work, struct text *directory);
bool scratch_close(struct work work, struct text directory);
const char *scratch_path(struct arena *arena, struct text directory, const char *name);

#endif
