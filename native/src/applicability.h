#ifndef RIGOR_APPLICABILITY_H
#define RIGOR_APPLICABILITY_H

#include "judge.h"
#include "profiles.h"

struct applicability_row {
    struct text label;
    struct text kind;
    struct floor_reasons reasons;
    struct text *declared;
    size_t declared_count;
    struct text *profiles;
    size_t profile_count;
    const char *techniques[TECHNIQUE_COUNT];
    size_t technique_count;
};

bool applicability_declared(struct judge_context *context, struct text label, const struct json_value *table, struct applicability_row *row);
void applicability_profiles(struct arena *arena, struct applicability_row *row);
void applicability_row_findings(struct judge_context *context, const struct applicability_row *row);
struct json_value *applicability_row_json(struct arena *arena, const struct applicability_row *row);

#endif
