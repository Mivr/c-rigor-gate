#ifndef RIGOR_DECOUPLING_STRIP_H
#define RIGOR_DECOUPLING_STRIP_H

#include "clex.h"

struct stripped {
    uint32_t *points;
    size_t count;
    size_t line;
};

struct stripped_line {
    const uint32_t *points;
    size_t count;
    size_t number;
};

struct stripped decoupling_strip(struct arena *arena, const struct clex_nfa *nfa, struct text source, bool literals);
bool stripped_next_line(const struct stripped *text, struct stripped_line *line);
size_t stripped_directive(const struct stripped_line *line);

#endif
