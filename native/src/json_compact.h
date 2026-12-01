#ifndef RIGOR_JSON_COMPACT_H
#define RIGOR_JSON_COMPACT_H

#include "failure.h"
#include "json.h"

bool json_compact_bytes(struct arena *arena, const struct json_value *value, struct text *bytes, struct failure *failure);

#endif
