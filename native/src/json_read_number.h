#ifndef RIGOR_JSON_READ_NUMBER_H
#define RIGOR_JSON_READ_NUMBER_H

#include "json_reader.h"

enum read_outcome json_read_scalar(struct json_reader *reader, struct json_value **value);
bool json_integer_digits_fit(struct arena *arena, struct text digits, struct failure *failure);
struct json_value *json_integer_from_digits(struct arena *arena, struct text digits);

#endif
