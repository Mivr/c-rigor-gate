#ifndef RIGOR_DECOUPLING_SCAN_H
#define RIGOR_DECOUPLING_SCAN_H

#include "buffer.h"
#include "clex.h"
#include "text_list.h"

struct source_declaration {
    size_t line;
    struct text text;
};

struct source_declarations {
    struct source_declaration *items;
    size_t count;
};

struct text_list decoupling_includes(struct arena *arena, const struct clex_nfa *nfa, struct text source);
struct source_declarations decoupling_declarations(struct arena *arena, const struct clex_nfa *nfa, struct text source);
void decoupling_identifiers(const struct clex_nfa *nfa, struct text source, struct buffer *names);
bool decoupling_defined_name(struct text declaration, struct text *name);

#endif
