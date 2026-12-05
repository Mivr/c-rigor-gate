#ifndef RIGOR_REALPATH_H
#define RIGOR_REALPATH_H

#include "arena.h"
#include "failure.h"
#include "text.h"

bool python_realpath(struct arena *arena, struct text path, struct text *resolved, struct failure *failure);

#endif
