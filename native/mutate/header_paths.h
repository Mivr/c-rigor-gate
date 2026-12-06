#ifndef RIGOR_HEADER_PATHS_H
#define RIGOR_HEADER_PATHS_H

#include "work.h"

struct header_place {
    struct text root;
    struct text cell;
};

struct text header_reading(struct arena *arena, const struct header_place *place, struct text path);
bool header_is_product(struct arena *arena, const struct header_place *place, struct text path);
struct list header_dependencies(struct arena *arena, struct text rule);

#endif
