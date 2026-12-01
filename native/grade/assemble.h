#ifndef RIGOR_ASSEMBLE_H
#define RIGOR_ASSEMBLE_H

#include "bundle_files.h"
#include "grading.h"
#include "text_set.h"

struct tree_overlay {
    struct text_set replaced;
    struct bundle_files files;
};

struct assembled_tree {
    const char *name;
    struct json_value *product;
    struct json_value *whole;
    struct json_value *findings;
    struct text archive;
    struct json_value *worker_image;
};

bool assemble_tree(const struct grading *grading, const struct tree_overlay *overlay, struct assembled_tree *tree);
bool assemble_gate_run(struct grading *grading, struct assembled_tree *tree, struct gate_result *result);

#endif
