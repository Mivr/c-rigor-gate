#include "toml_number.h"

#include "buffer.h"
#include "json_read_number.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct number_match {
    size_t end;
    int radix;
    bool is_float;
};

static int peek_at(const struct toml_reader *reader, size_t offset)
{
    return offset < reader->source.length ? (unsigned char)reader->source.bytes[offset] : TOML_END;
}

static bool is_radix_digit(int character, int radix)
{
    if (radix == 16) {
        return (character >= '0' && character <= '9') || ((character | 0x20) >= 'a' && (character | 0x20) <= 'f');
    }
    return character >= '0' && character < '0' + (radix < 10 ? radix : 10);
}

static size_t digit_run_end(const struct toml_reader *reader, size_t offset, int radix)
{
    if (!is_radix_digit(peek_at(reader, offset), radix)) {
        return offset;
    }
    offset++;
    for (;;) {
        if (is_radix_digit(peek_at(reader, offset), radix)) {
            offset++;
        } else if (peek_at(reader, offset) == '_' && is_radix_digit(peek_at(reader, offset + 1), radix)) {
            offset += 2;
        } else {
            return offset;
        }
    }
}

static bool match_prefixed(const struct toml_reader *reader, struct number_match *match)
{
    static const char prefixes[] = "xob";
    static const int radixes[] = {16, 8, 2};
    const char *prefix = peek_at(reader, reader->offset + 1) > 0 ? strchr(prefixes, peek_at(reader, reader->offset + 1)) : NULL;
    if (peek_at(reader, reader->offset) != '0' || prefix == NULL) {
        return false;
    }
    match->radix = radixes[prefix - prefixes];
    match->is_float = false;
    match->end = digit_run_end(reader, reader->offset + 2, match->radix);
    return match->end > reader->offset + 2;
}

static size_t optional_exponent(const struct toml_reader *reader, size_t offset)
{
    if (peek_at(reader, offset) != 'e' && peek_at(reader, offset) != 'E') {
        return offset;
    }
    size_t digits = offset + 1;
    if (peek_at(reader, digits) == '+' || peek_at(reader, digits) == '-') {
        digits++;
    }
    size_t end = digit_run_end(reader, digits, 10);
    return end > digits ? end : offset;
}

static bool match_decimal(const struct toml_reader *reader, struct number_match *match)
{
    size_t offset = reader->offset;
    if (peek_at(reader, offset) == '+' || peek_at(reader, offset) == '-') {
        offset++;
    }
    int first = peek_at(reader, offset);
    if (first < '0' || first > '9') {
        return false;
    }
    size_t integer_end = first == '0' ? offset + 1 : digit_run_end(reader, offset, 10);
    size_t fraction_end = peek_at(reader, integer_end) == '.' ? digit_run_end(reader, integer_end + 1, 10) : integer_end;
    fraction_end = fraction_end == integer_end + 1 ? integer_end : fraction_end;
    match->end = optional_exponent(reader, fraction_end);
    match->radix = 10;
    match->is_float = match->end > integer_end;
    return true;
}

static struct text without_underscores(struct arena *arena, struct text spelling, bool drop_plus)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < spelling.length; i++) {
        bool dropped = spelling.bytes[i] == '_' || (drop_plus && i == 0 && spelling.bytes[i] == '+');
        buffer_add(&out, spelling.bytes + i, dropped ? 0 : 1);
    }
    return buffer_text(&out);
}

static bool make_prefixed(struct toml_reader *reader, struct text digits, int radix, struct json_value **value)
{
    unsigned long long magnitude = 0;
    for (size_t i = 0; i < digits.length; i++) {
        int character = digits.bytes[i] | 0x20;
        unsigned long long digit = (unsigned long long)(character <= '9' ? character - '0' : character - 'a' + 10);
        if (magnitude > ((unsigned long long)LLONG_MAX - digit) / (unsigned long long)radix) {
            return toml_unsupported(reader, "TOML integers beyond 64 bits in base 2, 8 or 16");
        }
        magnitude = magnitude * (unsigned long long)radix + digit;
    }
    *value = json_integer(reader->arena, (long long)magnitude);
    return true;
}

static bool make_number(struct toml_reader *reader, const struct number_match *match, struct json_value **value)
{
    struct text spelling = {reader->source.bytes + reader->offset, match->end - reader->offset};
    reader->offset = match->end;
    if (match->radix != 10) {
        struct text digits = without_underscores(reader->arena, spelling, false);
        digits.bytes += 2;
        digits.length -= 2;
        return make_prefixed(reader, digits, match->radix, value);
    }
    struct text plain = without_underscores(reader->arena, spelling, true);
    if (match->is_float) {
        *value = json_float(reader->arena, strtod(plain.bytes, NULL));
        return true;
    }
    if (!json_integer_digits_fit(reader->arena, plain, reader->failure)) {
        return false;
    }
    *value = json_integer_from_digits(reader->arena, plain);
    return true;
}

static bool digits_in_range(const struct toml_reader *reader, size_t offset, const char *low, const char *high)
{
    int tens = peek_at(reader, offset);
    int units = peek_at(reader, offset + 1);
    int value = (tens - '0') * 10 + (units - '0');
    bool are_digits = tens >= '0' && tens <= '9' && units >= '0' && units <= '9';
    return are_digits && value >= (low[0] - '0') * 10 + (low[1] - '0') && value <= (high[0] - '0') * 10 + (high[1] - '0');
}

static bool looks_like_date(const struct toml_reader *reader)
{
    size_t offset = reader->offset;
    bool year = digits_in_range(reader, offset, "00", "99") && digits_in_range(reader, offset + 2, "00", "99");
    return year && peek_at(reader, offset + 4) == '-' && digits_in_range(reader, offset + 5, "01", "12") &&
           peek_at(reader, offset + 7) == '-' && digits_in_range(reader, offset + 8, "01", "31");
}

static bool looks_like_time(const struct toml_reader *reader)
{
    size_t offset = reader->offset;
    return digits_in_range(reader, offset, "00", "23") && peek_at(reader, offset + 2) == ':' &&
           digits_in_range(reader, offset + 3, "00", "59") && peek_at(reader, offset + 5) == ':' &&
           digits_in_range(reader, offset + 6, "00", "59");
}

static bool read_special_float(struct toml_reader *reader, struct json_value **value)
{
    static const char *const spellings[] = {"inf", "nan", "+inf", "+nan", "-inf", "-nan"};
    for (size_t i = 0; i < sizeof spellings / sizeof spellings[0]; i++) {
        if (toml_starts_with(reader, spellings[i])) {
            bool negative = spellings[i][0] == '-';
            double magnitude = strchr(spellings[i], 'i') != NULL ? HUGE_VAL : NAN;
            reader->offset += strlen(spellings[i]);
            *value = json_float(reader->arena, negative ? -magnitude : magnitude);
            return true;
        }
    }
    return toml_error_literal(reader, reader->offset, "Invalid value");
}

bool toml_read_scalar(struct toml_reader *reader, struct json_value **value)
{
    if (looks_like_date(reader) || looks_like_time(reader)) {
        return toml_unsupported(reader, "TOML dates and times");
    }
    struct number_match match;
    if (match_prefixed(reader, &match) || match_decimal(reader, &match)) {
        return make_number(reader, &match, value);
    }
    return read_special_float(reader, value);
}
