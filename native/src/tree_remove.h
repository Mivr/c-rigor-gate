#ifndef RIGOR_TREE_REMOVE_H
#define RIGOR_TREE_REMOVE_H

#include "arena.h"
#include "failure.h"

bool tree_remove(struct arena *arena, const char *path, struct failure *failure);

#endif
