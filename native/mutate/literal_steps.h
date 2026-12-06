#ifndef RIGOR_LITERAL_STEPS_H
#define RIGOR_LITERAL_STEPS_H

#include "work.h"

struct integer_literal {
    bool hexadecimal;
    struct text digits;
    struct text suffix;
};

struct named_steps {
    struct text raised;
    struct text lowered;
    bool lowers;
};

size_t literal_count_of(struct text value, const char *set);
bool literal_split(struct text value, struct integer_literal *literal);
struct text literal_increment(struct arena *arena, struct text digits, char last);
bool literal_named_steps(struct arena *arena, struct text value, struct named_steps *steps);

#endif
