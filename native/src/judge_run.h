#ifndef RIGOR_JUDGE_RUN_H
#define RIGOR_JUDGE_RUN_H

#include "gates.h"
#include "request.h"

int judge_run(const struct judge_request *request, const struct gate_spec *gate);

#endif
