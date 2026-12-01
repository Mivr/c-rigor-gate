#ifndef RIGOR_PLANNER_H
#define RIGOR_PLANNER_H

#include "grading.h"

struct planner {
    struct judge_context context;
    struct manifest manifest;
    struct gate_result result;
    struct failure problem;
};

void planner_open(const struct grading *grading, const char *gate, struct planner *planner);
void planner_give(struct planner *planner, const char *role, const char *path);
void planner_give_common(const struct grading *grading, struct planner *planner);
bool planner_judge(const struct grading *grading, struct planner *planner, struct gate_result *result);

#endif
