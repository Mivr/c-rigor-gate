#ifndef RIGOR_HISTORY_H
#define RIGOR_HISTORY_H

#include "decoupling_config.h"
#include "git_diff.h"
#include "gitfacts.h"
#include "product_layout.h"
#include "pyaccess.h"

struct history_scope {
    const struct product_config *product;
    const struct decoupling_config *frozen;
};

struct history {
    struct git_range range;
    struct text merge_base;
    struct json_value *changed;
    struct json_value *tree;
    struct json_value *frozen;
    struct gitfacts_blobs blobs;
};

bool history_read(const struct git *git, struct git_range range, struct history_scope scope, struct history *history);
struct json_value *history_document(struct arena *arena, const struct history *history);
bool history_write(struct pyaccess access, const char *directory, const struct history *history);

#endif
