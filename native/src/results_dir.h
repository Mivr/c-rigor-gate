#ifndef RIGOR_RESULTS_DIR_H
#define RIGOR_RESULTS_DIR_H

#include "judge.h"
#include "text_set.h"

struct results_entry {
    struct text label;
    struct text ident;
};

struct results_index {
    struct results_entry *entries;
    size_t count;
    struct text_set idents;
};

struct results_spec {
    const char *gate;
    const char *const *suffixes;
    size_t suffix_count;
    size_t required_count;
    bool wrap_json;
    bool null_is_missing;
};

bool results_fail(struct judge_context *context, const char *gate, struct text where, const char *why);
bool results_dir_load(struct judge_context *context, const struct results_spec *spec, const char *directory,
                      struct results_index *index);
char *results_path(struct arena *arena, const char *directory, struct text ident, const char *suffix);
bool results_json(struct judge_context *context, const char *path, bool wrap, struct json_value **document);
bool results_text(struct judge_context *context, const char *path, struct text *text);

#endif
