#ifndef RIGOR_C_NAMES_H
#define RIGOR_C_NAMES_H

#include "buffer.h"

bool c_name_is_digit(char byte);
bool c_name_is_alphanumeric(char byte);
bool c_name_is_identifier(struct text name);
bool c_name_is_keyword(struct text name);
bool c_name_is_plain_include(struct text path);
void c_name_add_upper(struct buffer *out, struct text name);

#endif
