#ifndef RIGOR_PYSTRING_H
#define RIGOR_PYSTRING_H

#include "arena.h"
#include "text.h"

enum py_decode { PY_DECODE_OK, PY_DECODE_SYNTAX, PY_DECODE_UNDECIDED };

struct py_literal {
    bool bytes;
    struct text value;
};

enum py_decode py_string_literal(struct arena *arena, struct text token, struct py_literal *literal);
enum py_decode py_fstring_text(struct arena *arena, struct text text, bool raw, struct text *value);

#endif
