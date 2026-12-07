#ifndef RIGOR_RESULT_H
#define RIGOR_RESULT_H

#include "failure.h"
#include "json.h"

enum severity { SEVERITY_ERROR, SEVERITY_INFO };

struct gate_result {
    struct text gate;
    struct json_value *findings;
    struct json_value *metadata;
};

void result_start(struct arena *arena, struct gate_result *result, struct text gate);
struct json_value *result_add_finding(struct arena *arena, struct gate_result *result, const char *rule,
                                      enum severity severity);
struct json_value *result_shared_text(struct arena *arena, const struct gate_result *result, const char *key, struct text value);
struct json_value *result_shared_integer(struct arena *arena, const struct gate_result *result, const char *key, long long value);
bool result_sort_findings(struct arena *arena, const struct json_value *findings, struct json_value **sorted, struct failure *failure);
bool result_passes(const struct gate_result *result);
bool result_bytes(struct arena *arena, const struct gate_result *result, struct text *bytes, struct failure *failure);
void result_internal_error(struct arena *arena, struct gate_result *result, const struct failure *failure);

#endif
