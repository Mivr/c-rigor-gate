#ifndef RIGOR_CODE_LINES_H
#define RIGOR_CODE_LINES_H

#include "clex.h"

size_t code_lines_count(struct arena *arena, const struct clex_nfa *lexer, struct text source);

#endif
