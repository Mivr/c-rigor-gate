#ifndef RIGOR_TURNS_H
#define RIGOR_TURNS_H

#include "grade.h"

extern const char turns_any_staged_gate[];

bool turns_take(struct grade *grade, const char *gate, bool *was_run, struct gate_result *result);

#endif
