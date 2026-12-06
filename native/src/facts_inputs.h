#ifndef RIGOR_FACTS_INPUTS_H
#define RIGOR_FACTS_INPUTS_H

#include "policy.h"
#include "third_party.h"

struct facts_inputs {
    struct facts_set facts;
    struct policy policy;
    struct third_party third;
    struct json_value *scopes;
};

#endif
