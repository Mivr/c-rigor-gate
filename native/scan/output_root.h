#ifndef RIGOR_SCAN_OUTPUT_ROOT_H
#define RIGOR_SCAN_OUTPUT_ROOT_H

#include "work.h"

enum { OUTPUT_ROOT_PREFIXES = 2 };

struct output_root {
    struct text base;
    struct text prefixes[OUTPUT_ROOT_PREFIXES];
    size_t prefix_count;
};

struct output_tree {
    struct text kind;
    struct text cell;
    struct text tail;
};

void output_root_open(struct arena *arena, struct text version, struct text base, struct output_root *root);
bool output_root_of_output(struct work work, struct text out, struct output_root *root);
bool output_root_tree(struct arena *arena, const struct output_root *root, struct text path, struct output_tree *tree);
bool output_root_vendor_tail(struct arena *arena, const struct output_root *root, const struct list *markers, struct text *path);

#endif
