#ifndef RIGOR_JUDGEMENT_H
#define RIGOR_JUDGEMENT_H

#include "stage.h"

struct judgement {
    const char *directory;
    bool was_run;
    struct gate_result result;
};

bool judgement_is_there(const struct stage_answer *answer, const char *gate);
bool judgement_read(const struct grading *grading, const struct stage_answer *answer, const char *gate, struct judgement *judgement);
bool judgement_merge(const struct grading *grading, struct json_value *metadata, const struct json_value *driver);

#endif
