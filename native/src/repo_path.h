#ifndef RIGOR_REPO_PATH_H
#define RIGOR_REPO_PATH_H

#include "arena.h"
#include "text.h"

struct text repo_path_display(struct arena *arena, struct text raw);
const char *repo_path_unsafe_reason(struct text path);

#endif
