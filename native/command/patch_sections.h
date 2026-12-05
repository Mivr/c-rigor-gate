#ifndef RIGOR_PATCH_SECTIONS_H
#define RIGOR_PATCH_SECTIONS_H

#include "git_diff.h"
#include "pytext.h"

struct patch_section {
    size_t start;
    size_t end;
};

struct patch_owner {
    size_t first;
    size_t count;
};

struct patch_sections {
    struct list lines;
    struct patch_section *items;
    size_t count;
    struct patch_owner *owners;
};

bool patch_sections_find(const struct git *git, struct text patch, const struct git_changes *changes, struct patch_sections *sections);

#endif
