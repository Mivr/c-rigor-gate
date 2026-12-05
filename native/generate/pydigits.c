#include "pydigits.h"

#include "buffer.h"
#include "json_read_number.h"
#include "pyint.h"

#include <string.h>

enum { MAX_PRINTED_DIGITS = 4300 };

struct signed_digits {
    bool negative;
    struct text digits;
};

static struct signed_digits digits_of(struct arena *arena, const struct json_value *value)
{
    struct text digits = value->digits;
    if (digits.length == 0) {
        struct buffer spelled;
        buffer_start(&spelled, arena);
        buffer_add_signed(&spelled, value->kind == JSON_INTEGER ? value->integer : value->kind == JSON_TRUE);
        digits = buffer_text(&spelled);
    }
    size_t sign = digits.bytes[0] == '-' ? 1 : 0;
    return (struct signed_digits){sign == 1, {digits.bytes + sign, digits.length - sign}};
}

static int add_digit(char *digit, int change)
{
    int value = *digit - '0' + change;
    *digit = (char)('0' + (value + 10) % 10);
    return value < 0 ? -1 : value / 10;
}

static struct text with_sign(char *digits, size_t size, bool negative)
{
    size_t start = 1;
    while (start + 1 < size && digits[start] == '0') {
        start++;
    }
    if (negative && digits[start] != '0') {
        digits[--start] = '-';
    }
    return (struct text){digits + start, size - start};
}

static struct text combine(struct arena *arena, struct signed_digits large, struct signed_digits small)
{
    int sign = large.negative == small.negative ? 1 : -1;
    size_t size = large.digits.length + 2;
    char *digits = arena_allocate(arena, size);
    memcpy(digits, "00", 2);
    memcpy(digits + 2, large.digits.bytes, large.digits.length);
    int carry = 0;
    for (size_t place = 0; place < small.digits.length || carry != 0; place++) {
        int digit = place < small.digits.length ? small.digits.bytes[small.digits.length - 1 - place] - '0' : 0;
        carry = add_digit(&digits[size - 1 - place], sign * digit + carry);
    }
    return with_sign(digits, size, large.negative);
}

struct json_value *pydigits_add(struct arena *arena, const struct json_value *left, const struct json_value *right)
{
    struct signed_digits first = digits_of(arena, left);
    struct signed_digits second = digits_of(arena, right);
    bool ordered = pyint_compare(first.digits, second.digits) >= 0;
    return json_integer_from_digits(arena, ordered ? combine(arena, first, second) : combine(arena, second, first));
}

bool pydigits_all_print(struct pyaccess access, const struct json_value *value)
{
    static const char why[] = "Exceeds the limit (4300 digits) for integer string conversion; use sys.set_int_max_str_digits() to increase the limit";
    if (value->kind == JSON_INTEGER) {
        size_t sign = value->digits.length > 0 && value->digits.bytes[0] == '-' ? 1 : 0;
        return value->digits.length - sign <= MAX_PRINTED_DIGITS || pyaccess_raise(access, "ValueError", text_of(why));
    }
    if (value->kind != JSON_ARRAY && value->kind != JSON_OBJECT) {
        return true;
    }
    for (size_t i = 0; i < value->count; i++) {
        if (!pydigits_all_print(access, value->kind == JSON_ARRAY ? value->items[i] : value->members[i].value)) {
            return false;
        }
    }
    return true;
}
