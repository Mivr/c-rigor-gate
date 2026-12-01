#ifndef RIGOR_BASELINE_SEED_H
#define RIGOR_BASELINE_SEED_H

#include "baselines.h"

bool baseline_seed_entries(struct pyaccess access, struct text check, const struct json_value *result, struct baseline *entries);
bool baseline_seed_render(struct pyaccess access, struct text check, const struct baseline *entries, struct text *file);

#endif
