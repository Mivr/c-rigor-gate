#ifndef RIGOR_BASE_LOCKS_H
#define RIGOR_BASE_LOCKS_H

#include "grading.h"

bool base_locks_write(const struct grading *grading, const struct git *git, struct text merge_base);
const char *base_locks_path(const struct grading *grading);

#endif
