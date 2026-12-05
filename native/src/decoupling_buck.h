#ifndef RIGOR_DECOUPLING_BUCK_H
#define RIGOR_DECOUPLING_BUCK_H

#include "buffer.h"
#include "decoupling_model.h"

struct buck_file {
    struct text path;
    struct text package;
    struct text_list files;
};

struct buck_files {
    struct buck_file *items;
    size_t count;
};

struct buck_files decoupling_buck_files(struct arena *arena, const struct text_list *paths);
bool decoupling_buck_targets(struct arena *arena, const struct decoupling_tree *tree, const struct buck_file *file,
                             struct buffer *targets);

#endif
