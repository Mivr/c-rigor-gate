#ifndef RIGOR_LATER_H
#define RIGOR_LATER_H

#include "grade.h"

bool later_write_perf(struct grade *grade);
bool later_run(struct grade *grade);
bool later_run_witness(struct grade *grade, bool with_tests);

#endif
