#ifndef RIGOR_MODES_DIR_H
#define RIGOR_MODES_DIR_H

#include "facts.h"

struct mode_item {
    const char *kind;
    struct text item;
    struct text file;
    struct json_value *line;
};

struct mode_items {
    struct mode_item *items;
    size_t count;
};

struct mode_unit {
    struct text name;
    struct mode_items items;
};

struct mode_target {
    struct text label;
    struct mode_unit *units;
    size_t count;
};

struct mode_dir {
    struct mode_target *targets;
    size_t count;
    size_t units;
};

bool modes_load_dir(struct arena *arena, const char *directory, struct mode_dir *dir, struct failure *failure);
int mode_item_compare(const struct mode_item *left, const struct mode_item *right);

#endif
