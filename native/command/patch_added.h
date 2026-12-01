#ifndef RIGOR_PATCH_ADDED_H
#define RIGOR_PATCH_ADDED_H

#include "json.h"
#include "patch_sections.h"

struct patch_added {
    struct json_value *lines;
    struct json_value *error;
};

struct text latin_text(struct arena *arena, struct text raw);
bool patch_added_read(const struct git *git, struct text patch, const struct git_changes *changes, struct patch_added **added);

#endif
