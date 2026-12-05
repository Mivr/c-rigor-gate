#ifndef RIGOR_ASCII_TEXT_H
#define RIGOR_ASCII_TEXT_H

#include "pyaccess.h"

bool ascii_require(struct pyaccess access, struct text bytes);
struct text ascii_replaced(struct arena *arena, struct text bytes);
bool ascii_encodable(struct pyaccess access, struct text value);

#endif
