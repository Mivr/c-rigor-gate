#ifndef RIGOR_NATIVE_TEXT_H
#define RIGOR_NATIVE_TEXT_H

#include "buffer.h"
#include "failure.h"

struct text native_text_decode(struct arena *arena, const char *native);
bool native_text_encode(struct arena *arena, struct text text, struct text *native, struct failure *failure);
void native_text_print_error(struct arena *arena, struct text line);

#endif
