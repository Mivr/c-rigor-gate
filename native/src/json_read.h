#ifndef RIGOR_JSON_READ_H
#define RIGOR_JSON_READ_H

#include "failure.h"
#include "json.h"

bool json_parse(struct arena *arena, struct text input, struct json_value **result, struct failure *failure);
bool json_parse_loose(struct arena *arena, struct text input, struct json_value **result, struct failure *failure);
bool json_parse_hooked(struct arena *arena, struct text input, struct json_value **result, struct failure *failure);
bool json_parse_loose_bytes(struct arena *arena, struct text input, struct json_value **result, struct failure *failure);
bool json_parse_shared_bytes(struct arena *arena, struct text input, const struct json_value **result, struct failure *failure);

#endif
