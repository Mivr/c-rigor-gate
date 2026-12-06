#ifndef RIGOR_RATCHET_KEYS_H
#define RIGOR_RATCHET_KEYS_H

#include "pyaccess.h"

enum ratchet_direction { RATCHET_DOWN, RATCHET_UP, RATCHET_SHRINK };

struct ratchet_path {
    struct text *parts;
    size_t count;
};

struct ratchet_leaf {
    struct ratchet_path path;
    const struct json_value *value;
    enum ratchet_direction direction;
};

struct ratchet_leaves {
    struct ratchet_leaf *items;
    size_t count;
    size_t capacity;
};

bool ratchet_keys_spec(struct pyaccess access, const struct json_value *table, struct ratchet_leaves *spec);
bool ratchet_keys_flatten(struct pyaccess access, const struct json_value *table, const struct ratchet_leaves *spec,
                          struct ratchet_leaves *flat);
bool ratchet_keys_distinct(struct pyaccess access, const struct ratchet_leaves *sets, size_t set_count);
int ratchet_path_compare(struct ratchet_path left, struct ratchet_path right);
struct text ratchet_path_text(struct arena *arena, struct ratchet_path path);

#endif
