#ifndef RIGOR_VERDICT_GRADE_H
#define RIGOR_VERDICT_GRADE_H

#include "verdict_inputs.h"
#include "verdict_write.h"

struct verdict_grade {
    struct verdict_place place;
    struct verdict_facts facts;
    struct text order;
    struct text check_classes;
    struct text head;
    const char *approvals;
    const char *resolved;
    const char *sign_key;
};

bool verdict_grade_core(struct pyaccess access, const struct verdict_grade *grade, struct gate_documents *documents, struct json_value **core);
bool verdict_grade_write(struct command *command, const struct verdict_grade *grade, int *exit_code);

#endif
