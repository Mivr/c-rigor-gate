#ifndef RIGOR_OPTION_INTEGER_H
#define RIGOR_OPTION_INTEGER_H

#include "json.h"

size_t option_digits_length(const char *value);
struct json_value *option_integer(struct arena *arena, struct text spelling);

#endif
