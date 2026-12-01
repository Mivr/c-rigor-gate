#ifndef RIGOR_WITNESS_FILES_H
#define RIGOR_WITNESS_FILES_H

#include "assemble.h"

struct witness_trees {
    const struct assembled_tree *head;
    const struct assembled_tree *witness;
};

bool witness_files_read_role(struct grading *grading);
bool witness_files_check(const struct grading *grading);
bool witness_files_overlay(const struct grading *grading, const struct assembled_tree *head, const struct text_set *judged, struct tree_overlay *overlay);
bool witness_files_same(const struct grading *grading, const struct witness_trees *trees, const struct text_set *judged, struct text_set *same);

#endif
