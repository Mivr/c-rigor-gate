#ifndef RIGOR_NORMALISE_H
#define RIGOR_NORMALISE_H

#include "json.h"
#include "work.h"

struct text normalise_reason(struct arena *arena, struct text reason);
bool normalise_results(struct work work, struct text results, struct text *normal);
bool normalise_is_check_failure(struct text reason);
long long normalise_status(int status, bool timed_out);

#endif
