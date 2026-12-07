#ifndef RIGOR_SCAN_PRODUCT_ROOT_H
#define RIGOR_SCAN_PRODUCT_ROOT_H

#include "work.h"

struct product_root {
    struct text cell;
    bool nested;
    struct text base;
};

bool product_root_open(struct work work, struct text rendered, struct text base, struct product_root *root);
bool product_root_holds(const struct product_root *root, struct text path);
bool product_root_relative(struct work work, const struct product_root *root, struct text path, struct text *relative);
struct text product_root_below(const struct product_root *root, struct text path);

#endif
