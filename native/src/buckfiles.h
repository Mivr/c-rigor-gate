#ifndef RIGOR_BUCKFILES_H
#define RIGOR_BUCKFILES_H

#include "buffer.h"
#include "judge.h"
#include "pyast.h"
#include "regex.h"
#include "text_set.h"

struct buck_owner {
    struct text directory;
    struct text name;
};

struct buck_reference {
    struct text path;
    size_t line;
    struct text label;
};

struct buck_patterns {
    struct regex dep_label;
    struct regex so_label;
    struct regex glob;
};

struct buck_walk {
    struct judge_context *context;
    const struct text_set *allowed;
    const struct text_set *test_allowed;
    struct buck_patterns patterns;
    struct buffer tests;
    struct buffer sims;
    struct buffer sos;
    struct buffer so_references;
    struct buffer calls;
    struct buffer names;
    struct buffer structures;
};

struct buck_site {
    struct buck_walk *walk;
    struct text path;
    size_t line;
};

void buck_walk_start(struct buck_walk *walk, struct judge_context *context);
bool buck_walk_root(struct buck_walk *walk, const char *root);
void buck_statements(struct buck_walk *walk, struct text path, const struct py_node *module);
void buck_target_findings(struct buck_walk *walk);
void buck_finding(const struct buck_site *site, const char *rule, const char *key, const char *value);
struct text buck_too_deep_reason(struct arena *arena);
bool buck_value_ok(const struct buck_patterns *patterns, struct text macro, const struct py_node *keyword);
bool buck_is_string(const struct py_node *node);
bool buck_is_string_list(const struct py_node *node);
size_t buck_positional(const struct py_node *call);
size_t buck_keyword_count(const struct py_node *call);
const struct py_node *buck_keyword_at(const struct py_node *call, size_t index);
bool buck_name_is(const struct py_node *node, const char *name);
struct text buck_macro(struct text name);

#endif
