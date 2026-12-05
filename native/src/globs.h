#ifndef RIGOR_GLOBS_H
#define RIGOR_GLOBS_H

#include "arena.h"
#include "failure.h"

struct glob {
    struct text pattern;
    struct text *segments;
    size_t count;
};

struct path_parts {
    struct text *parts;
    size_t count;
};

bool glob_compile(struct arena *arena, struct text pattern, struct glob *glob, struct failure *failure);
struct path_parts glob_split_path(struct arena *arena, struct text path);
bool glob_matches(const struct glob *glob, struct path_parts path);

#endif
