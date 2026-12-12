#ifndef RIGOR_JSON_WRITE_H
#define RIGOR_JSON_WRITE_H

#include "buffer.h"
#include "failure.h"
#include "json.h"

bool json_write_canonical(struct buffer *out, const struct json_value *value, struct failure *failure);
void json_add_integer(struct buffer *out, const struct json_value *value);
bool json_canonical_bytes(struct arena *arena, const struct json_value *value, struct text *bytes, struct failure *failure);
bool json_add_sort_key(struct buffer *out, const struct json_value *value, struct failure *failure);
bool json_add_canonical(struct buffer *out, const struct json_value *value, struct failure *failure);

#endif
