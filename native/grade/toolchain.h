#ifndef RIGOR_TOOLCHAIN_H
#define RIGOR_TOOLCHAIN_H

#include "grading.h"

bool toolchain_gate_run(const struct grading *grading, struct gate_result *result);
bool toolchain_require_verified(const struct grading *grading, const char *tree);

#endif
