#include "float_format.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    MAX_SIGNIFICANT_DIGITS = 17,
    DIGITS_CAPACITY = 24,
    SCIENTIFIC_CAPACITY = 40,
    FIXED_LOW_EXPONENT = -4,
    FIXED_HIGH_EXPONENT = 16,
    LAST_DIGIT = 10,
    LAST_TWO_DIGITS = 100,
    DECIMAL_BASE = 10
};

struct decimal {
    char digits[DIGITS_CAPACITY];
    size_t digit_count;
    int exponent;
};

struct longest {
    double magnitude;
    unsigned long long digits;
    int exponent;
    double below;
    double above;
};

static unsigned long long scientific_digits(double magnitude, int precision, int *exponent)
{
    char scientific[SCIENTIFIC_CAPACITY];
    snprintf(scientific, sizeof scientific, "%.*e", precision - 1, magnitude);
    unsigned long long digits = 0;
    const char *cursor = scientific;
    for (; *cursor != 'e'; cursor++) {
        if (*cursor >= '0' && *cursor <= '9') {
            digits = digits * DECIMAL_BASE + (unsigned long long)(*cursor - '0');
        }
    }
    *exponent = atoi(cursor + 1) - (precision - 1);
    return digits;
}

static bool digits_read_back(unsigned long long digits, int exponent, double magnitude)
{
    char scientific[SCIENTIFIC_CAPACITY];
    snprintf(scientific, sizeof scientific, "%llue%d", digits, exponent);
    return strtod(scientific, NULL) == magnitude;
}

static bool rounded_reads_back(const struct longest *longest, unsigned long long rounded)
{
    const double conversion_error = 0.51;
    bool over = rounded > longest->digits;
    double distance = (double)(over ? rounded - longest->digits : longest->digits - rounded);
    double half_gap = over ? longest->above : longest->below;
    if (distance + conversion_error < half_gap) {
        return true;
    }
    return distance - conversion_error <= half_gap && digits_read_back(rounded, longest->exponent, longest->magnitude);
}

static unsigned long long without_last_digit(const struct longest *longest)
{
    unsigned long long rest = longest->digits % LAST_DIGIT;
    if (rest * 2 != LAST_DIGIT) {
        return longest->digits - rest + (rest * 2 > LAST_DIGIT ? LAST_DIGIT : 0);
    }
    int exponent;
    unsigned long long digits = scientific_digits(longest->magnitude, MAX_SIGNIFICANT_DIGITS - 1, &exponent);
    return digits * LAST_DIGIT;
}

static unsigned long long shortest_digits(const struct longest *longest)
{
    unsigned long long rest = longest->digits % LAST_TWO_DIGITS;
    unsigned long long rounded = longest->digits - rest + (rest * 2 > LAST_TWO_DIGITS ? LAST_TWO_DIGITS : 0);
    if (rounded_reads_back(longest, rounded)) {
        return rounded;
    }
    rounded = without_last_digit(longest);
    if (rounded_reads_back(longest, rounded)) {
        return rounded;
    }
    bool power_of_two = longest->below < longest->above && rounded < longest->digits;
    return power_of_two && rounded_reads_back(longest, rounded + LAST_DIGIT) ? rounded + LAST_DIGIT : longest->digits;
}

static unsigned long long normal_digits(double magnitude, int *exponent)
{
    struct longest longest = {.magnitude = magnitude};
    longest.digits = scientific_digits(magnitude, MAX_SIGNIFICANT_DIGITS, &longest.exponent);
    int binary_exponent;
    double fraction = frexp(magnitude, &binary_exponent);
    longest.above = DBL_EPSILON / 4 / fraction * (double)longest.digits;
    longest.below = fraction == 0.5 ? longest.above / 2 : longest.above;
    *exponent = longest.exponent;
    return shortest_digits(&longest);
}

static unsigned long long subnormal_digits(double magnitude, int *exponent)
{
    unsigned long long digits = 0;
    for (int precision = 1; precision <= MAX_SIGNIFICANT_DIGITS; precision++) {
        digits = scientific_digits(magnitude, precision, exponent);
        if (digits_read_back(digits, *exponent, magnitude)) {
            break;
        }
    }
    return digits;
}

static void shortest_decimal(double magnitude, struct decimal *decimal)
{
    int exponent;
    unsigned long long digits = magnitude < DBL_MIN ? subnormal_digits(magnitude, &exponent) : normal_digits(magnitude, &exponent);
    while (digits % DECIMAL_BASE == 0) {
        digits /= DECIMAL_BASE;
        exponent++;
    }
    size_t start = sizeof decimal->digits;
    for (; digits > 0; digits /= DECIMAL_BASE) {
        decimal->digits[--start] = (char)('0' + digits % DECIMAL_BASE);
    }
    decimal->digit_count = sizeof decimal->digits - start;
    memmove(decimal->digits, decimal->digits + start, decimal->digit_count);
    decimal->exponent = exponent + (int)decimal->digit_count - 1;
}

static void add_zeros(struct buffer *out, int count)
{
    for (int i = 0; i < count; i++) {
        buffer_add_byte(out, '0');
    }
}

static void add_fixed(struct buffer *out, const struct decimal *decimal)
{
    int point = decimal->exponent + 1;
    int digit_count = (int)decimal->digit_count;
    if (point <= 0) {
        buffer_add_string(out, "0.");
        add_zeros(out, -point);
        buffer_add(out, decimal->digits, decimal->digit_count);
        return;
    }
    if (point >= digit_count) {
        buffer_add(out, decimal->digits, decimal->digit_count);
        add_zeros(out, point - digit_count);
        buffer_add_string(out, ".0");
        return;
    }
    buffer_add(out, decimal->digits, (size_t)point);
    buffer_add_byte(out, '.');
    buffer_add(out, decimal->digits + point, decimal->digit_count - (size_t)point);
}

static void add_scientific(struct buffer *out, const struct decimal *decimal)
{
    buffer_add_byte(out, decimal->digits[0]);
    if (decimal->digit_count > 1) {
        buffer_add_byte(out, '.');
        buffer_add(out, decimal->digits + 1, decimal->digit_count - 1);
    }
    buffer_add_string(out, decimal->exponent < 0 ? "e-" : "e+");
    int magnitude = decimal->exponent < 0 ? -decimal->exponent : decimal->exponent;
    if (magnitude < 10) {
        buffer_add_byte(out, '0');
    }
    buffer_add_signed(out, magnitude);
}

static bool add_special(struct buffer *out, double number)
{
    if (isnan(number)) {
        buffer_add_string(out, "nan");
        return true;
    }
    if (isinf(number)) {
        buffer_add_string(out, number < 0 ? "-inf" : "inf");
        return true;
    }
    if (number == 0.0) {
        buffer_add_string(out, signbit(number) ? "-0.0" : "0.0");
        return true;
    }
    return false;
}

void float_format_python(struct buffer *out, double number)
{
    if (add_special(out, number)) {
        return;
    }
    if (number < 0) {
        buffer_add_byte(out, '-');
    }
    struct decimal decimal;
    shortest_decimal(fabs(number), &decimal);
    if (decimal.exponent >= FIXED_LOW_EXPONENT && decimal.exponent < FIXED_HIGH_EXPONENT) {
        add_fixed(out, &decimal);
    } else {
        add_scientific(out, &decimal);
    }
}
