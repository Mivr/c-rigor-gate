#ifndef RIGOR_MUTANTS_PERF_H
#define RIGOR_MUTANTS_PERF_H

#include "mutants_plan.h"
#include "mutants_verdict.h"

struct module_perf {
    const struct planned_module *module;
    const struct json_value *evidence;
};

bool mutants_load_evidence(struct judge_context *context, const char *directory, struct json_value **evidence);
bool mutants_perf_apply(struct module_run *run, const struct module_perf *perf, struct json_value **summary);

#endif
