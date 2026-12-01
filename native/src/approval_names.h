#ifndef RIGOR_APPROVAL_NAMES_H
#define RIGOR_APPROVAL_NAMES_H

#include "gitfacts.h"
#include "judge.h"

bool approval_names_is_approval_file(struct text base_name);
void approval_names_findings(struct judge_context *context, const struct git_tree_entry *tree, size_t count);

#endif
