#ifndef RIGOR_TOML_READ_H
#define RIGOR_TOML_READ_H

#include "failure.h"
#include "json.h"

bool toml_parse(struct arena *arena, struct text input, struct json_value **result, struct failure *failure);

#endif
