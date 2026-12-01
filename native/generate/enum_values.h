#ifndef RIGOR_ENUM_VALUES_H
#define RIGOR_ENUM_VALUES_H

#include "failure.h"
#include "json.h"

struct enum_value {
    struct text name;
    struct text number;
};

struct enum_values {
    struct enum_value *items;
    size_t count;
};

bool enum_name_is_taken(struct text name);
bool enum_values_parse(struct arena *arena, const struct json_value *items, struct enum_values *values, struct failure *failure);

#endif
