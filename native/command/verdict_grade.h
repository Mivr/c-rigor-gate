#ifndef RIGOR_VERDICT_GRADE_H
#define RIGOR_VERDICT_GRADE_H

#include "verdict_inputs.h"
#include "verdict_write.h"

struct verdict_grade {
    struct verdict_place place;
    struct verdict_facts facts;
    struct text order;
    struct text head;
    const char *approvals;
    const char *resolved;
};

bool verdict_grade_write(struct command *command, const struct verdict_grade *grade, int *exit_code);

#endif
