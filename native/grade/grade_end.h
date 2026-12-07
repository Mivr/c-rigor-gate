#ifndef RIGOR_GRADE_END_H
#define RIGOR_GRADE_END_H

#include "grading.h"

bool grade_end_adopt(const struct grading *grading);
bool grade_end_begin(struct grading *grading);
bool grade_end_finish(const struct grading *grading);
bool grade_end_early(const struct grading *grading);

#endif
