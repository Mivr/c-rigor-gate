#ifndef RIGOR_TREE_FILES_H
#define RIGOR_TREE_FILES_H

#include "git_objects.h"
#include "grading.h"

struct tree_file {
    struct text path;
    struct text data;
    bool executable;
};

struct tree_writer {
    const struct grading *grading;
    const char *root;
    struct json_value *manifest;
};

bool tree_write(const struct tree_writer *writer, const struct tree_file *file);
bool tree_write_link(const struct tree_writer *writer, struct text path, struct text target);
bool tree_place(const struct grading *grading, const char *root, struct text path, const char **place);

#endif
