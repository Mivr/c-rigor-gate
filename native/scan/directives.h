#ifndef RIGOR_SCAN_DIRECTIVES_H
#define RIGOR_SCAN_DIRECTIVES_H

#include "work.h"

struct definition {
    bool undefines;
    struct text name;
    struct text rest;
};

struct line_marker {
    struct text digits;
    struct text file;
    struct text flags;
};

struct refusal {
    size_t line;
    const char *rule;
    const char *reason;
};

size_t directive_blanks(struct text line, size_t offset);
bool directive_body(struct text line, struct text *body);
bool directive_word(struct text body, const char *word, struct text *rest);
bool directive_definition(struct text line, struct definition *definition);
bool directive_pragma(struct text line, struct text *rest);
bool directive_marker(struct text line, struct line_marker *marker);
struct text directive_normal(struct arena *arena, struct text body);
void directive_refusals(struct arena *arena, const struct list *lines, struct list *refusals);
bool source_refusals(struct work work, struct text source, struct list *refusals);

#endif
