#ifndef RIGOR_GIT_DIFF_H
#define RIGOR_GIT_DIFF_H

#include "git_run.h"

struct git_range {
    struct text base;
    struct text head;
};

struct git_changed {
    struct text old_mode;
    struct text new_mode;
    struct text status;
    struct text path;
    struct text old_blob;
    struct text new_blob;
};

struct git_changes {
    struct git_changed *items;
    size_t count;
};

bool git_raw_changes(const struct git *git, struct git_range range, struct git_changes *changes);
bool git_full_patch(const struct git *git, struct git_range range, struct text *patch);

#endif
