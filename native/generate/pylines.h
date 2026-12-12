#ifndef RIGOR_PYLINES_H
#define RIGOR_PYLINES_H

#include "arena.h"
#include "failure.h"

bool pylines_decode(struct arena *arena, struct text raw, struct text *contents, struct failure *failure);
bool pylines_read_text(struct arena *arena, const char *path, struct text *contents, struct failure *failure);

#endif
