#ifndef RIGOR_UTF8_H
#define RIGOR_UTF8_H

#include "arena.h"
#include "failure.h"
#include "text.h"

struct utf8_problem {
    size_t start;
    size_t end;
    const char *reason;
};

bool utf8_find_problem(struct text input, struct utf8_problem *problem);
size_t utf8_valid_length(struct text input, size_t offset);
size_t utf8_invalid_length(struct text input, size_t offset);
unsigned long utf8_decode(struct text input, size_t offset, size_t *length);
size_t utf8_encode(unsigned long code_point, char *out);
size_t utf8_count_code_points(struct text input, size_t end);
bool utf8_is_python_space(unsigned long code_point);
bool utf8_require_valid(struct arena *arena, struct text input, struct failure *failure);
bool utf8_require_encodable(struct arena *arena, struct text input, struct failure *failure);

#endif
