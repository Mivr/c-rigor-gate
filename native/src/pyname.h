#ifndef RIGOR_PYNAME_H
#define RIGOR_PYNAME_H

#include "text.h"

enum py_name_lookup { PY_NAME_FOUND, PY_NAME_UNKNOWN, PY_NAME_UNDECIDED };

struct py_named_character {
    const char *name;
    unsigned long code_point;
};

const struct py_named_character *py_named_characters(size_t *count);
enum py_name_lookup py_name_lookup(struct text name, unsigned long *code_point);

#endif
