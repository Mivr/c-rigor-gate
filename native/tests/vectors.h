#ifndef RIGOR_TESTS_VECTORS_H
#define RIGOR_TESTS_VECTORS_H

#include "failure.h"
#include "json.h"

typedef bool vector_parser(struct arena *arena, struct text input, struct json_value **result, struct failure *failure);

int vectors_check(const char *directory, const char *file_name, vector_parser *parse);

#endif
