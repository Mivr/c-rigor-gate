#ifndef RIGOR_INPUTS_H
#define RIGOR_INPUTS_H

#include "assemble.h"

struct input_file {
    const char *name;
    struct text data;
};

bool inputs_write(const struct grading *grading, const struct assembled_tree *tree);
bool inputs_write_programs(const struct grading *grading, const char *tree);
bool inputs_add(const struct grading *grading, const char *tree, const struct input_file *file);
bool inputs_replace(const struct grading *grading, const char *tree, const struct input_file *file);

#endif
