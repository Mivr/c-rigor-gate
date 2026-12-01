#ifndef RIGOR_PYINT_H
#define RIGOR_PYINT_H

#include "json.h"
#include "pyaccess.h"

struct text pyint_digits(struct arena *arena, const struct json_value *integer);
int pyint_compare(struct text left, struct text right);
struct text pyint_add(struct arena *arena, struct text left, struct text right);
struct text pyint_subtract(struct arena *arena, struct text larger, struct text smaller);
struct text pyint_round_up(struct arena *arena, struct text signed_digits, long long multiple);
struct text pyint_tenth(struct text digits);
bool pyint_divides(struct arena *arena, struct text divisor, struct text dividend);
bool pyint_to_double(struct pyaccess access, struct text digits, double *value);
bool pyint_true_divide(struct pyaccess access, struct text dividend, struct text divisor, double *quotient);
bool pyint_floor(struct pyaccess access, double value, struct text *digits);
double pyint_log2(struct arena *arena, struct text digits);
bool pyint_is_unsigned_word(const struct json_value *integer);

#endif
