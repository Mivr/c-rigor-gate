#ifndef RIGOR_VERDICT_INPUTS_H
#define RIGOR_VERDICT_INPUTS_H

#include "verdict.h"

struct verdict_facts {
    const struct json_value *hashes;
    const char *tree;
    struct text gate_commit;
    struct text product;
    struct text tier;
    bool gate_clean;
    bool uncached;
};

extern const char *const verdict_tiers[];
enum { VERDICT_TIER_COUNT = 2 };
enum { VERDICT_FORMAT_FIRST = 1, VERDICT_FORMAT = 2 };

bool verdict_inputs_build(struct pyaccess access, const struct verdict_facts *facts, const struct gate_documents *documents,
                          struct json_value **inputs);
bool verdict_inputs_complete(struct arena *arena, const struct json_value *inputs, long long format);
struct json_value *verdict_inputs_missing(struct arena *arena, const struct json_value *inputs, long long format);
const struct json_value *verdict_metadata(const struct gate_documents *documents, const char *gate);

#endif
