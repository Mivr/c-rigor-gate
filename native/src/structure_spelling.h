#ifndef RIGOR_STRUCTURE_SPELLING_H
#define RIGOR_STRUCTURE_SPELLING_H

#include "arena.h"
#include "text.h"

size_t spelling_words(struct text spelled, struct text *words, size_t capacity);
struct text spelling_without_arrays(struct arena *arena, struct text spelled);
struct text spelling_without_atomic(struct arena *arena, struct text spelled);
bool spelling_has(struct text spelled, char byte);
struct text spelling_strip(struct text value, bool right);

#endif
