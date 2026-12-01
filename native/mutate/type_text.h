#ifndef RIGOR_TYPE_TEXT_H
#define RIGOR_TYPE_TEXT_H

#include "json.h"
#include "work.h"

enum return_class { RETURNS_UNKNOWN, RETURNS_VOID, RETURNS_SCALAR, RETURNS_STRUCT };

bool type_is_aggregate(struct text type);
bool type_names_complex(struct text type);
bool type_return(struct arena *arena, struct text function_type, struct text *returned);
enum return_class type_return_class(struct arena *arena, struct text function_type, const struct json_value *typedefs);
bool type_is_empty_record(struct text expression, struct text type);

#endif
