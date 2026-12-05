#ifndef RIGOR_BUNDLE_FILES_H
#define RIGOR_BUNDLE_FILES_H

#include "directory.h"
#include "judge.h"

enum bundle_kind { BUNDLE_DIRECTORY, BUNDLE_REGULAR, BUNDLE_LINK, BUNDLE_SPECIAL };

struct bundle_file {
    struct text path;
    struct text data;
};

struct bundle_files {
    struct bundle_file *items;
    size_t count;
};

struct bundle_reader {
    struct judge_context *context;
    const char *prefix;
    const char *shown;
    bool refuse_empty_root;
};

bool bundle_fail(const struct bundle_reader *reader, const char *what, struct text detail);
bool bundle_kind_of(const struct bundle_reader *reader, const char *path, enum bundle_kind *kind);
bool bundle_list(const struct bundle_reader *reader, const char *path, struct directory_listing *listing);
bool bundle_read_regular(const struct bundle_reader *reader, const char *path, struct text *data);
bool bundle_walk(const struct bundle_reader *reader, const char *root, struct bundle_files *files);
const struct bundle_file *bundle_find(const struct bundle_files *files, struct text path);

#endif
