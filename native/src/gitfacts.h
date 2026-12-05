#ifndef RIGOR_GITFACTS_H
#define RIGOR_GITFACTS_H

#include "failure.h"
#include "json.h"
#include "pyaccess.h"
#include "text_set.h"

struct git_added {
    struct json_value *number;
    struct text line;
};

struct git_change {
    struct json_value *new_blob;
    struct json_value *patch_error;
    struct git_added *added;
    size_t added_count;
    struct json_value *old_mode;
    struct json_value *new_mode;
    struct json_value *status;
    struct text path;
};

struct git_tree_entry {
    struct json_value *blob;
    struct json_value *mode;
    struct text path;
};

struct gitfacts_blobs {
    struct text_set names;
    struct text *contents;
};

struct gitfacts {
    const char *directory;
    const struct gitfacts_blobs *blobs;
    struct json_value *document;
    struct git_change *changed;
    size_t changed_count;
    struct git_tree_entry *tree;
    size_t tree_count;
};

bool gitfacts_load(struct arena *arena, const char *directory, struct gitfacts *facts, struct failure *failure);
bool gitfacts_from_document(struct arena *arena, struct gitfacts *facts, struct failure *failure);
bool gitfacts_blob(struct pyaccess access, const struct gitfacts *facts, const struct json_value *blob, struct text *bytes);

#endif
