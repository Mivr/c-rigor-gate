#ifndef RIGOR_SCAN_PYTEXT_H
#define RIGOR_SCAN_PYTEXT_H

#include "work.h"

struct text text_slice(struct text value, size_t start, size_t end);
struct text text_from(struct text value, size_t start);
size_t text_find(struct text value, struct text wanted, size_t start);
bool text_contains(struct text value, const char *wanted);
struct text text_concat(struct arena *arena, struct text left, struct text right);
struct text text_replace_all(struct arena *arena, struct text value, struct text wanted, struct text replacement);

struct text pytext_decode(struct arena *arena, struct text bytes);
struct text pytext_strip(struct text value);
struct list pytext_splitlines(struct arena *arena, struct text value);
struct list pytext_split_words(struct arena *arena, struct text value);
struct list pytext_split_on(struct arena *arena, struct text value, char separator);
struct text pytext_upper_ascii(struct arena *arena, struct text value);
bool pytext_is_lowercase(struct text value);

#endif
