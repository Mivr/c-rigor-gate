#include "pyint.h"

#include "buffer.h"
#include "pycheck.h"
#include "pyratio.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { EXACT_DOUBLE_DIGITS = 16, FLOOR_DIGITS = 400 };

struct text pyint_digits(struct arena *arena, const struct json_value *integer)
{
    if (integer->digits.length > 0) {
        return integer->digits;
    }
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_signed(&out, integer->integer);
    return buffer_text(&out);
}

int pyint_compare(struct text left, struct text right)
{
    if (left.length != right.length) {
        return left.length < right.length ? -1 : 1;
    }
    return text_compare(left, right);
}

static unsigned digit_from_right(struct text digits, size_t place)
{
    return place < digits.length ? (unsigned)(digits.bytes[digits.length - 1 - place] - '0') : 0;
}

static struct text without_leading_zeros(const char *digits, size_t length)
{
    size_t start = 0;
    while (start + 1 < length && digits[start] == '0') {
        start++;
    }
    struct text trimmed = {digits + start, length - start};
    return trimmed;
}

struct text pyint_add(struct arena *arena, struct text left, struct text right)
{
    size_t length = (left.length > right.length ? left.length : right.length) + 1;
    char *sum = arena_allocate(arena, length + 1);
    unsigned carry = 0;
    for (size_t i = 0; i < length; i++) {
        unsigned digit = carry + digit_from_right(left, i) + digit_from_right(right, i);
        sum[length - 1 - i] = (char)('0' + digit % 10);
        carry = digit / 10;
    }
    return without_leading_zeros(sum, length);
}

struct text pyint_tenth(struct text digits)
{
    if (digits.length <= 1) {
        return text_of("0");
    }
    digits.length--;
    return digits;
}

static bool at_least(const char *rest, size_t width, struct text divisor)
{
    for (size_t i = 0; i < width; i++) {
        char wanted = (char)('0' + digit_from_right(divisor, width - 1 - i));
        if (rest[i] != wanted) {
            return rest[i] > wanted;
        }
    }
    return true;
}

static void subtract(char *rest, size_t width, struct text divisor)
{
    int borrow = 0;
    for (size_t i = 0; i < width; i++) {
        int digit = rest[width - 1 - i] - '0' - borrow - (int)digit_from_right(divisor, i);
        borrow = digit < 0 ? 1 : 0;
        rest[width - 1 - i] = (char)('0' + digit + 10 * borrow);
    }
}

static unsigned long long remainder_of(struct text digits, unsigned long long divisor)
{
    unsigned long long rest = 0;
    for (size_t i = 0; i < digits.length; i++) {
        rest = (rest * 10 + (unsigned long long)(digits.bytes[i] - '0')) % divisor;
    }
    return rest;
}

struct text pyint_subtract(struct arena *arena, struct text larger, struct text smaller)
{
    char *rest = arena_copy(arena, larger.bytes, larger.length);
    subtract(rest, larger.length, smaller);
    return without_leading_zeros(rest, larger.length);
}

struct text pyint_round_up(struct arena *arena, struct text signed_digits, long long multiple)
{
    bool negative = signed_digits.bytes[0] == '-';
    struct text digits = {signed_digits.bytes + (negative ? 1 : 0), signed_digits.length - (negative ? 1 : 0)};
    long long rest = (long long)remainder_of(digits, (unsigned long long)multiple);
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_signed(&out, negative || rest == 0 ? rest : multiple - rest);
    if (!negative) {
        return pyint_add(arena, digits, buffer_text(&out));
    }
    struct text magnitude = pyint_subtract(arena, digits, buffer_text(&out));
    if (magnitude.bytes[0] == '0') {
        return magnitude;
    }
    buffer_start(&out, arena);
    buffer_add_byte(&out, '-');
    buffer_add_text(&out, magnitude);
    return buffer_text(&out);
}

bool pyint_divides(struct arena *arena, struct text divisor, struct text dividend)
{
    size_t width = divisor.length + 1;
    char *rest = arena_allocate(arena, width);
    memset(rest, '0', width);
    for (size_t i = 0; i < dividend.length; i++) {
        memmove(rest, rest + 1, width - 1);
        rest[width - 1] = dividend.bytes[i];
        while (at_least(rest, width, divisor)) {
            subtract(rest, width, divisor);
        }
    }
    return without_leading_zeros(rest, width).bytes[0] == '0';
}

static const char *terminated(struct arena *arena, struct text digits)
{
    return arena_copy(arena, digits.bytes, digits.length);
}

bool pyint_to_double(struct pyaccess access, struct text digits, double *value)
{
    errno = 0;
    *value = strtod(terminated(access.arena, digits), NULL);
    if (errno == ERANGE && isinf(*value)) {
        return pyaccess_raise(access, "OverflowError", text_of("int too large to convert to float"));
    }
    return true;
}

static bool exact_in_double(struct text digits)
{
    struct text limit = text_of("9007199254740992");
    return digits.length < EXACT_DOUBLE_DIGITS || pyint_compare(digits, limit) <= 0;
}

bool pyint_true_divide(struct pyaccess access, struct text dividend, struct text divisor, double *quotient)
{
    if (exact_in_double(dividend) && exact_in_double(divisor)) {
        *quotient = strtod(terminated(access.arena, dividend), NULL) / strtod(terminated(access.arena, divisor), NULL);
        return true;
    }
    struct pyratio ratio = pyratio_of(access.arena, dividend, divisor);
    *quotient = ldexp(ratio.fraction, ratio.exponent);
    return !isinf(*quotient) || pyaccess_raise(access, "OverflowError", text_of("integer division result too large for a float"));
}

bool pyint_floor(struct pyaccess access, double value, struct text *digits)
{
    if (isnan(value)) {
        return pyaccess_raise(access, "ValueError", text_of("cannot convert float NaN to integer"));
    }
    if (isinf(value)) {
        return pyaccess_raise(access, "OverflowError", text_of("cannot convert float infinity to integer"));
    }
    struct buffer out;
    buffer_start(&out, access.arena);
    char *place = buffer_reserve(&out, FLOOR_DIGITS);
    int written = snprintf(place, FLOOR_DIGITS, "%.0f", floor(value));
    buffer_commit(&out, (size_t)written);
    *digits = buffer_text(&out);
    return true;
}

double pyint_log2(struct arena *arena, struct text digits)
{
    double rounded = strtod(terminated(arena, digits), NULL);
    if (!isinf(rounded)) {
        return log2(rounded);
    }
    struct pyratio scaled = pyratio_of(arena, digits, text_of("1"));
    return log2(scaled.fraction) + (double)scaled.exponent;
}

bool pyint_is_unsigned_word(const struct json_value *integer)
{
    struct text limit = text_of("18446744073709551616");
    return json_is_natural(integer) && (integer->digits.length == 0 || pyint_compare(integer->digits, limit) < 0);
}
