#ifndef RIGOR_HISTORY_LAYOUT_H
#define RIGOR_HISTORY_LAYOUT_H

#include "git_objects.h"
#include "product_layout.h"

struct history_layout {
    const struct product_config *product;
    struct layout_globs always;
};

struct history_layout history_layout_of(struct arena *arena, const struct product_config *product);
bool history_layout_copies(struct arena *arena, const struct history_layout *layout, const struct git_entry *entry);

#endif
