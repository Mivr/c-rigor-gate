#ifndef RIGOR_SCAN_HEX_INTEGER_H
#define RIGOR_SCAN_HEX_INTEGER_H

#include "work.h"

enum hex_outcome { HEX_READ, HEX_NOT_A_NUMBER, HEX_TOO_LONG };

enum hex_outcome hex_integer_digits(struct arena *arena, struct text value, struct text *decimal);
int decimal_compare(struct text left, struct text right);

#endif
