#ifndef RIGOR_GIT_OBJECTS_H
#define RIGOR_GIT_OBJECTS_H

#include "git_run.h"

struct git_entry {
    struct text mode;
    struct text kind;
    struct text blob;
    struct text path;
};

struct git_entries {
    struct git_entry *items;
    size_t count;
};

bool git_list_tree(const struct git *git, struct text commit, struct git_entries *entries);
bool git_read_blobs(const struct git *git, const struct text *blobs, size_t count, struct text *contents);

#endif
