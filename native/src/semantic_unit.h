#ifndef RIGOR_SEMANTIC_UNIT_H
#define RIGOR_SEMANTIC_UNIT_H

#include "facts.h"
#include "judge.h"
#include "policy.h"

struct unit_scope {
    struct judge_context *context;
    const struct facts *facts;
    const struct facts_unit *unit;
    const struct policy_module *module;
    const struct policy *policy;
};

bool semantic_unit_findings(const struct unit_scope *scope);

#endif
