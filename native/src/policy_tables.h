#ifndef RIGOR_POLICY_TABLES_H
#define RIGOR_POLICY_TABLES_H

#include "judge.h"

struct policy_tables {
    const struct json_value *object;
    struct json_member *sorted;
    size_t count;
};

bool policy_tables_read(struct judge_context *context, const struct json_value *document, struct policy_tables *tables);
bool policy_tables_check_labels(struct judge_context *context, const struct policy_tables *tables);
const struct json_value *policy_tables_find(const struct policy_tables *tables, struct text label);
void policy_tables_obsolete(struct judge_context *context, const struct policy_tables *tables);

#endif
