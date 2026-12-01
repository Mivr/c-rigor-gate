#ifndef RIGOR_PYSET_H
#define RIGOR_PYSET_H

#include "pyaccess.h"

struct pyset {
    struct json_value **items;
    size_t count;
};

void pyset_build(struct arena *arena, struct json_value *const *items, size_t count, struct pyset *set);
bool pyset_has(const struct pyset *set, const struct json_value *value);
struct pyset pyset_distinct(struct arena *arena, struct json_value *const *items, size_t count);
bool pyset_sorted(struct pyaccess access, struct json_value *const *items, size_t count, struct json_value **list);

#endif
