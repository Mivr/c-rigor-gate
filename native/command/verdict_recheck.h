#ifndef RIGOR_VERDICT_RECHECK_H
#define RIGOR_VERDICT_RECHECK_H

#include "json.h"

void verdict_recheck(struct arena *arena, const struct json_value *core, struct json_value *problems);

#endif
