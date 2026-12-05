#ifndef RIGOR_UNICODE_NORMAL_H
#define RIGOR_UNICODE_NORMAL_H

#include "arena.h"

#include <stdbool.h>
#include <stddef.h>

struct code_points {
    unsigned long *items;
    size_t count;
};

struct code_points unicode_normalize(struct arena *arena, struct code_points input, bool compatibility);
struct code_points unicode_casefold(struct arena *arena, struct code_points input);
struct code_points unicode_lower(struct arena *arena, struct code_points input);
bool unicode_is_xid_start(unsigned long code_point);
bool unicode_is_xid_continue(unsigned long code_point);
bool unicode_is_alnum(unsigned long code_point);
bool unicode_is_decimal(unsigned long code_point);
bool unicode_is_digit(unsigned long code_point);
int unicode_decimal_digit(unsigned long code_point);
bool unicode_is_space(unsigned long code_point);
bool unicode_is_upper(unsigned long code_point);

#endif
