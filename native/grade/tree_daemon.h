#ifndef RIGOR_TREE_DAEMON_H
#define RIGOR_TREE_DAEMON_H

#include "child.h"
#include "grading.h"

const char *tree_path(const struct grading *grading, const char *tree, const char *name);
const char *tree_buck(const struct grading *grading, const char *tree);
struct buck_call {
    const char *tree;
    const struct text *words;
    size_t count;
};

bool tree_buck_run(const struct grading *grading, const struct buck_call *buck, struct child_result *result);
bool tree_daemon_stop(const struct grading *grading, const char *tree, size_t *left);
bool tree_daemon_require_stopped(const struct grading *grading, const char *tree, size_t left);

#endif
