#include "hex_integer.h"

#include "pyint.h"
#include "pytext.h"
#include "unicode_classes.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

enum { HEX_DIGITS_LIMIT = 3600, DECIMAL_DIGITS_LIMIT = 4300, LIMB = 1000000000, LIMB_DIGITS = 9, HEX_DIGITS_PER_LIMB = 7 };
enum { SMALL_HEX_DIGITS = 16, SMALL_CAPACITY = 20 };

struct decimal_number {
    unsigned long long *limbs;
    size_t count;
};

static struct text to_ascii(struct arena *arena, struct text value)
{
    struct buffer out;
    buffer_start(&out, arena);
    size_t offset = 0;
    while (offset < value.length) {
        size_t length = 0;
        unsigned long code_point = utf8_decode(value, offset, &length);
        int digit = code_point < 0x80 ? -1 : unicode_decimal_digit(code_point);
        if (code_point < 0x80) {
            buffer_add_byte(&out, (char)code_point);
        } else if (digit >= 0) {
            buffer_add_unsigned(&out, (unsigned)digit);
        } else {
            buffer_add_byte(&out, unicode_is_space(code_point) ? ' ' : '?');
        }
        offset += length;
    }
    return buffer_text(&out);
}

static int hex_value(char letter)
{
    if (letter >= '0' && letter <= '9') {
        return letter - '0';
    }
    char lower = (char)(letter | 0x20);
    return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
}

static struct text without_prefix(struct text value)
{
    bool prefixed = value.length >= 2 && value.bytes[0] == '0' && (value.bytes[1] | 0x20) == 'x';
    struct text rest = prefixed ? text_from(value, 2) : value;
    return prefixed && rest.length > 0 && rest.bytes[0] == '_' ? text_from(rest, 1) : rest;
}

static bool collect_digits(struct buffer *out, struct text value)
{
    bool underscore = true;
    for (size_t i = 0; i < value.length; i++) {
        if (value.bytes[i] == '_' && !underscore) {
            underscore = true;
            continue;
        }
        int digit = hex_value(value.bytes[i]);
        if (digit < 0) {
            return false;
        }
        underscore = false;
        if (digit > 0 || out->length > 0) {
            buffer_add_byte(out, (char)digit);
        }
    }
    return !underscore;
}

static void multiply_add(struct decimal_number *number, unsigned digit)
{
    unsigned long long carry = digit;
    for (size_t i = 0; i < number->count; i++) {
        unsigned long long limb = number->limbs[i] * 16 + carry;
        number->limbs[i] = limb % LIMB;
        carry = limb / LIMB;
    }
    if (carry > 0) {
        number->limbs[number->count++] = carry;
    }
}

static void add_limb(struct buffer *out, unsigned long long limb)
{
    char digits[LIMB_DIGITS];
    for (size_t i = LIMB_DIGITS; i > 0; i--) {
        digits[i - 1] = (char)('0' + limb % 10);
        limb /= 10;
    }
    buffer_add(out, digits, sizeof digits);
}

static struct text decimal_digits(struct arena *arena, struct text digits)
{
    struct decimal_number number = {NULL, 0};
    number.limbs = arena_allocate(arena, (digits.length / HEX_DIGITS_PER_LIMB + 1) * sizeof *number.limbs);
    for (size_t i = 0; i < digits.length; i++) {
        multiply_add(&number, (unsigned)digits.bytes[i]);
    }
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_unsigned(&out, number.count > 0 ? number.limbs[number.count - 1] : 0);
    for (size_t i = number.count; i > 1; i--) {
        add_limb(&out, number.limbs[i - 2]);
    }
    return buffer_text(&out);
}

static bool read_small(struct arena *arena, struct text value, struct text *decimal)
{
    unsigned long long number = 0;
    for (size_t i = 0; i < value.length; i++) {
        int digit = hex_value(value.bytes[i]);
        if (digit < 0) {
            return false;
        }
        number = number * 16 + (unsigned)digit;
    }
    char digits[SMALL_CAPACITY];
    size_t start = sizeof digits;
    do {
        digits[--start] = (char)('0' + number % 10);
        number /= 10;
    } while (number > 0);
    decimal->bytes = arena_copy(arena, digits + start, sizeof digits - start);
    decimal->length = sizeof digits - start;
    return true;
}

static enum hex_outcome read_any(struct arena *arena, struct text value, struct text *decimal)
{
    struct text ascii = pytext_strip(to_ascii(arena, value));
    bool negative = ascii.length > 0 && ascii.bytes[0] == '-';
    bool has_sign = negative || (ascii.length > 0 && ascii.bytes[0] == '+');
    struct buffer digits;
    buffer_start(&digits, arena);
    buffer_add(&digits, "", 0);
    if (!collect_digits(&digits, without_prefix(text_from(ascii, has_sign ? 1 : 0)))) {
        return HEX_NOT_A_NUMBER;
    }
    if (digits.length > HEX_DIGITS_LIMIT) {
        return HEX_TOO_LONG;
    }
    *decimal = decimal_digits(arena, buffer_text(&digits));
    if (decimal->length > DECIMAL_DIGITS_LIMIT) {
        return HEX_TOO_LONG;
    }
    if (negative && !text_is(*decimal, "0")) {
        *decimal = text_concat(arena, text_of("-"), *decimal);
    }
    return HEX_READ;
}

enum hex_outcome hex_integer_digits(struct arena *arena, struct text value, struct text *decimal)
{
    bool small = value.length > 0 && value.length <= SMALL_HEX_DIGITS && read_small(arena, value, decimal);
    return small ? HEX_READ : read_any(arena, value, decimal);
}

int decimal_compare(struct text left, struct text right)
{
    bool left_negative = left.bytes[0] == '-';
    bool right_negative = right.bytes[0] == '-';
    if (left_negative != right_negative) {
        return left_negative ? -1 : 1;
    }
    return left_negative ? pyint_compare(right, left) : pyint_compare(left, right);
}
