#ifndef RIGOR_DECOUPLING_MODEL_H
#define RIGOR_DECOUPLING_MODEL_H

#include "clex.h"
#include "failure.h"
#include "text_list.h"
#include "text_set.h"

struct decoupling_target {
    struct text label;
    struct text kind;
    struct text package;
    struct text private_prefix;
    struct text_list srcs;
    struct text_list headers;
    struct text_list deps;
    struct text_list exported_deps;
    size_t position;
    size_t *links;
};

typedef bool decoupling_read(void *state, struct text path, struct text *bytes);

struct decoupling_tree {
    struct text_list paths;
    decoupling_read *read;
    void *state;
    struct failure *failure;
    size_t extra_frames;
    bool builds_read;
};

struct decoupling_include {
    struct text path;
    size_t first_owner;
    size_t owner_count;
};

struct decoupling_file {
    bool read;
    struct text text;
    struct decoupling_include *includes;
    size_t include_count;
};

struct decoupling_owner {
    struct text header;
    size_t target;
};

struct decoupling_model {
    struct arena *arena;
    struct decoupling_tree tree;
    struct clex_nfa lexer;
    struct text_set paths;
    struct decoupling_file *files;
    struct decoupling_target *targets;
    size_t count;
    struct decoupling_owner *owners;
    size_t owner_count;
    size_t *visited;
    size_t *stack;
    size_t visit;
};

extern const size_t decoupling_no_target;

bool decoupling_model_load(struct arena *arena, const struct decoupling_tree *tree, struct decoupling_model *model);
size_t decoupling_find(const struct decoupling_model *model, struct text label);
bool decoupling_text(struct decoupling_model *model, struct text path, struct text *text);
bool decoupling_includes_of(struct decoupling_model *model, struct text path, const struct decoupling_file **file);
size_t decoupling_closure(struct decoupling_model *model, size_t target, const size_t **reached);
size_t decoupling_link_count(const struct decoupling_target *target);
struct text decoupling_dep(const struct decoupling_target *target, size_t index);
bool decoupling_is_library(const struct decoupling_target *target);
bool decoupling_is_generated(struct text kind);

#endif
