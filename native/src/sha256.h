#ifndef RIGOR_SHA256_H
#define RIGOR_SHA256_H

#include "buffer.h"

void sha256_hex(struct buffer *out, struct text data);
struct text sha256_text(struct arena *arena, struct text data);

#endif
