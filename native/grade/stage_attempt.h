#ifndef RIGOR_STAGE_ATTEMPT_H
#define RIGOR_STAGE_ATTEMPT_H

#include "child.h"
#include "stage.h"

struct attempt {
    const struct grading *grading;
    const struct stage *stage;
    struct text ident;
    const char *record;
    const char *part;
    const char *log;
    struct text why;
};

void stage_attempt_open(const struct grading *grading, const struct stage *stage, const char *part, struct attempt *attempt);
bool stage_attempt_plan(struct attempt *attempt);
const char *stage_attempt_path(const struct attempt *attempt, const char *suffix);
bool stage_attempt_launch(const struct attempt *attempt, struct child_result *result);
bool stage_attempt_finish(struct attempt *attempt, const struct child_result *result, struct stage_answer *answer);
bool stage_attempt_print_retry(const struct attempt *attempt);

#endif
