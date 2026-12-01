#include "pyratio.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

enum { WORD_BITS = 32, DECIMAL_BASE = 10, QUOTIENT_BITS = 56 };

struct natural {
    uint32_t *words;
    size_t count;
};

static struct natural natural_of(struct arena *arena, struct text digits, size_t spare)
{
    struct natural number = {arena_allocate(arena, (digits.length / 9 + spare + 2) * sizeof(uint32_t)), 0};
    for (size_t i = 0; i < digits.length; i++) {
        uint64_t carry = (uint64_t)(digits.bytes[i] - '0');
        for (size_t j = 0; j < number.count; j++) {
            carry += (uint64_t)number.words[j] * DECIMAL_BASE;
            number.words[j] = (uint32_t)carry;
            carry >>= WORD_BITS;
        }
        if (carry != 0) {
            number.words[number.count++] = (uint32_t)carry;
        }
    }
    return number;
}

static size_t bit_length(const struct natural *number)
{
    size_t bits = number->count * WORD_BITS;
    for (uint32_t top = number->words[number->count - 1]; top < (UINT32_C(1) << (WORD_BITS - 1)); top *= 2) {
        bits--;
    }
    return bits;
}

static void shift_left(struct natural *number, size_t bits)
{
    size_t whole = bits / WORD_BITS;
    unsigned part = (unsigned)(bits % WORD_BITS);
    memmove(number->words + whole, number->words, number->count * sizeof *number->words);
    memset(number->words, 0, whole * sizeof *number->words);
    number->count += whole;
    uint64_t carry = 0;
    for (size_t i = whole; i < number->count; i++) {
        carry |= (uint64_t)number->words[i] << part;
        number->words[i] = (uint32_t)carry;
        carry >>= WORD_BITS;
    }
    number->words[number->count] = (uint32_t)carry;
    number->count += carry != 0 ? 1 : 0;
}

static void halve(struct natural *number)
{
    uint32_t carry = 0;
    for (size_t i = number->count; i > 0; i--) {
        uint32_t word = number->words[i - 1];
        number->words[i - 1] = carry << (WORD_BITS - 1) | word >> 1;
        carry = word & 1;
    }
    number->count -= number->words[number->count - 1] == 0 ? 1 : 0;
}

static bool is_smaller(const struct natural *left, const struct natural *right)
{
    if (left->count != right->count) {
        return left->count < right->count;
    }
    size_t place = left->count;
    while (place > 0 && left->words[place - 1] == right->words[place - 1]) {
        place--;
    }
    return place > 0 && left->words[place - 1] < right->words[place - 1];
}

static void subtract(struct natural *left, const struct natural *right)
{
    uint32_t borrow = 0;
    for (size_t i = 0; i < left->count; i++) {
        uint64_t taken = (uint64_t)(i < right->count ? right->words[i] : 0) + borrow;
        borrow = left->words[i] < taken ? 1 : 0;
        left->words[i] = (uint32_t)(left->words[i] - taken);
    }
    while (left->count > 0 && left->words[left->count - 1] == 0) {
        left->count--;
    }
}

static uint64_t quotient_bits(struct natural *rest, struct natural *divisor)
{
    uint64_t quotient = 0;
    shift_left(divisor, QUOTIENT_BITS - 1);
    for (int i = 0; i < QUOTIENT_BITS; i++) {
        bool fits = !is_smaller(rest, divisor);
        if (fits) {
            subtract(rest, divisor);
        }
        quotient = quotient * 2 + (fits ? 1 : 0);
        halve(divisor);
    }
    return rest->count > 0 ? quotient | 1 : quotient;
}

struct pyratio pyratio_of(struct arena *arena, struct text dividend, struct text divisor)
{
    size_t spare = (dividend.length > divisor.length ? dividend.length : divisor.length) / 9 + 4;
    struct natural top = natural_of(arena, dividend, spare);
    struct natural bottom = natural_of(arena, divisor, spare);
    struct pyratio ratio = {0.0, 0};
    if (top.count == 0) {
        return ratio;
    }
    int shift = QUOTIENT_BITS - 1 - ((int)bit_length(&top) - (int)bit_length(&bottom));
    shift_left(shift > 0 ? &top : &bottom, (size_t)(shift > 0 ? shift : -shift));
    ratio.fraction = frexp((double)quotient_bits(&top, &bottom), &ratio.exponent);
    ratio.exponent -= shift;
    return ratio;
}
