#ifndef RIGOR_PATTERNS_H
#define RIGOR_PATTERNS_H

#include "regex.h"

struct pattern_set {
    struct regex *regexes;
    struct regex *rests;
    size_t count;
};

struct pattern_line {
    struct text path;
    struct text line;
    struct text above;
};

bool patterns_compile(struct arena *arena, struct pattern_set *set);
const char *patterns_id(size_t index);
bool patterns_is_secret(size_t index);
void patterns_matching(struct arena *arena, const struct pattern_set *set, const struct pattern_line *line, bool *hits);
bool patterns_is_binary_name(struct text path);
struct text patterns_latin1(struct arena *arena, struct text raw);

#endif
