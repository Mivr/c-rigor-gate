#ifndef RIGOR_PYNUMERAL_H
#define RIGOR_PYNUMERAL_H

#include "pyaccess.h"

bool pynumeral_is_digits(struct text value);
bool pynumeral_integer(struct pyaccess access, struct text value, struct text *digits);

#endif
