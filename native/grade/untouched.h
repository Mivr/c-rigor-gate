#ifndef RIGOR_UNTOUCHED_H
#define RIGOR_UNTOUCHED_H

#include "assemble.h"

struct untouched_files;

bool untouched_record(const struct grading *grading, const struct assembled_tree *tree, struct untouched_files **files);
bool untouched_require(const struct grading *grading, const struct untouched_files *files);

#endif
