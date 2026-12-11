#ifndef RIGOR_STRUCTURE_JUDGE_H
#define RIGOR_STRUCTURE_JUDGE_H

#include "judge.h"
#include "text_set.h"

struct structure_labels {
    struct json_value **items;
    size_t count;
};

struct structure_policy {
    struct text_set listed;
    struct text_set trusted;
    struct text_set allow_unions;
    struct text cast_module;
    const struct json_value *callbacks;
};

bool structure_judge(struct judge_context *context);
bool structure_policy_read(struct judge_context *context, const char *path, struct structure_policy *policy);
bool structure_report(struct judge_context *context, const char *directory, const struct structure_policy *policy);
bool structure_grade_policy(struct judge_context *context, struct text_set *listed, struct text_set *allow);
bool structure_generated_policy(struct judge_context *context, const struct structure_labels *built, const struct text_set *allow,
                                struct text_set *listed);
bool structure_header_findings(struct judge_context *context, const struct json_value *plan);
bool structure_grade_callbacks(struct judge_context *context, const struct json_value **callbacks);

#endif
