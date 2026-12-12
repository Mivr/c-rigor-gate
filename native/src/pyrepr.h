#ifndef RIGOR_PYREPR_H
#define RIGOR_PYREPR_H

#include "buffer.h"
#include "json.h"

void pyrepr_text(struct buffer *out, struct text value);
void pyrepr_bytes(struct buffer *out, struct text value);
void pyrepr_value(struct buffer *out, const struct json_value *value);
void pystr_value(struct buffer *out, const struct json_value *value);
void pystr_whole(struct buffer *out, const struct json_value *value);

#endif
