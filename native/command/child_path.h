#ifndef RIGOR_CHILD_PATH_H
#define RIGOR_CHILD_PATH_H

#include "arena.h"
#include "text.h"

struct text child_path(struct arena *arena);
char **child_path_candidates(struct arena *arena, struct text path, struct text program);
char **child_path_environment(struct arena *arena, struct text path, char *const *others);

#endif
