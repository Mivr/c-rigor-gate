#ifndef RIGOR_STAGE_H
#define RIGOR_STAGE_H

#include "event_log.h"
#include "grading.h"

struct stage {
    const char *name;
    const char *tree;
    struct json_value *plan;
    const struct text *settings;
    size_t setting_count;
};

struct stage_answer {
    const char *tree;
    const struct json_value *document;
    struct event_summary events;
};

bool stage_run(const struct grading *grading, const struct stage *stage, struct stage_answer *answer);
const char *stage_output(const struct grading *grading, const struct stage_answer *answer, const struct json_value *where);
const struct json_value *stage_answer_about(const struct stage_answer *answer, const char *what, const char *gate);

#endif
