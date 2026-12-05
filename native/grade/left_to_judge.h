#ifndef RIGOR_LEFT_TO_JUDGE_H
#define RIGOR_LEFT_TO_JUDGE_H

#include "grading.h"

void left_to_judge_note(const struct grading *grading, const char *gate, const struct failure *problem);
bool left_to_judge_confirm(const struct grading *grading, const char *gate, const struct gate_result *result);

#endif
