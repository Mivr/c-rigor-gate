#ifndef RIGOR_CODE_TEXT_H
#define RIGOR_CODE_TEXT_H

#include "work.h"

size_t code_skip_literal(struct text code, size_t offset);
bool code_call_end(struct text code, size_t name_end, size_t *end);
bool code_is_balanced(struct arena *arena, struct text code);
struct text code_normalise(struct arena *arena, struct text code);

#endif
