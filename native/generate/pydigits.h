#ifndef RIGOR_PYDIGITS_H
#define RIGOR_PYDIGITS_H

#include "pyaccess.h"

struct json_value *pydigits_add(struct arena *arena, const struct json_value *left, const struct json_value *right);
bool pydigits_all_print(struct pyaccess access, const struct json_value *value);

#endif
