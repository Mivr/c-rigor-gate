#ifndef RIGOR_CLONE_GATE_H
#define RIGOR_CLONE_GATE_H

#include "grading.h"

bool clone_gate_take_head(struct grading *grading);
bool clone_gate_run(struct grading *grading, struct gate_result *result);

#endif
