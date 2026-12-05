#include "json_read_number.h"

#include "buffer.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct word {
    const char *spelling;
    enum json_kind kind;
};

static const struct word words[] = {{"null", JSON_NULL}, {"true", JSON_TRUE}, {"false", JSON_FALSE}};
static const char *const constants[] = {"NaN", "Infinity", "-Infinity"};

static bool is_digit_at(const struct json_reader *reader, size_t offset)
{
    return offset < reader->input.length && reader->input.bytes[offset] >= '0' && reader->input.bytes[offset] <= '9';
}

static void skip_digits(struct json_reader *reader)
{
    while (is_digit_at(reader, reader->offset)) {
        reader->offset++;
    }
}

static bool read_fraction(struct json_reader *reader)
{
    if (!json_reader_looking_at(reader, '.') || !is_digit_at(reader, reader->offset + 1)) {
        return false;
    }
    reader->offset += 2;
    skip_digits(reader);
    return true;
}

static bool read_exponent(struct json_reader *reader)
{
    size_t start = reader->offset;
    bool marked = json_reader_looking_at(reader, 'e') || json_reader_looking_at(reader, 'E');
    if (!marked || start + 1 >= reader->input.length) {
        return false;
    }
    reader->offset++;
    bool signed_exponent = json_reader_looking_at(reader, '-') || json_reader_looking_at(reader, '+');
    if (signed_exponent && reader->offset + 1 < reader->input.length) {
        reader->offset++;
    }
    size_t digits_start = reader->offset;
    skip_digits(reader);
    if (reader->offset == digits_start) {
        reader->offset = start;
        return false;
    }
    return true;
}

enum { PYTHON_INT_MAX_STR_DIGITS = 4300 };

bool json_integer_digits_fit(struct arena *arena, struct text digits, struct failure *failure)
{
    size_t count = digits.length > 0 && digits.bytes[0] == '-' ? digits.length - 1 : digits.length;
    if (count <= PYTHON_INT_MAX_STR_DIGITS) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "Exceeds the limit (4300 digits) for integer string conversion: value has ");
    buffer_add_unsigned(&message, count);
    buffer_add_string(&message, " digits; use sys.set_int_max_str_digits() to increase the limit");
    return failure_raise(failure, "ValueError", buffer_text(&message));
}

struct json_value *json_integer_from_digits(struct arena *arena, struct text digits)
{
    bool negative = digits.length > 0 && digits.bytes[0] == '-';
    unsigned long long magnitude = 0;
    unsigned long long limit = negative ? (unsigned long long)LLONG_MAX + 1 : (unsigned long long)LLONG_MAX;
    for (size_t i = negative ? 1 : 0; i < digits.length; i++) {
        unsigned digit = (unsigned)(digits.bytes[i] - '0');
        if (magnitude > (limit - digit) / 10) {
            struct json_value *big = json_new(arena, JSON_INTEGER);
            big->digits = digits;
            return big;
        }
        magnitude = magnitude * 10 + digit;
    }
    long long number = negative ? (long long)(0 - magnitude) : (long long)magnitude;
    return json_integer(arena, number);
}

static bool read_integer_part(struct json_reader *reader)
{
    size_t start = reader->offset;
    if (json_reader_looking_at(reader, '-')) {
        reader->offset++;
    }
    if (!is_digit_at(reader, reader->offset)) {
        reader->offset = start;
        return false;
    }
    if (json_reader_looking_at(reader, '0')) {
        reader->offset++;
    } else {
        skip_digits(reader);
    }
    return true;
}

static enum read_outcome read_number(struct json_reader *reader, struct json_value **value)
{
    size_t start = reader->offset;
    if (!read_integer_part(reader)) {
        return READ_NOTHING;
    }
    bool has_fraction = read_fraction(reader);
    bool has_exponent = read_exponent(reader);
    struct text spelling = {reader->input.bytes + start, reader->offset - start};
    if (!has_fraction && !has_exponent) {
        if (!json_integer_digits_fit(reader->arena, spelling, reader->failure)) {
            return READ_FAILED;
        }
        *value = json_integer_from_digits(reader->arena, spelling);
        (*value)->flags = text_is(spelling, "-0") ? JSON_NEGATIVE_ZERO : 0;
        return READ_DONE;
    }
    char *terminated = arena_copy(reader->arena, spelling.bytes, spelling.length);
    *value = json_float(reader->arena, strtod(terminated, NULL));
    return READ_DONE;
}

static enum read_outcome read_constant(struct json_reader *reader, const char *name, struct json_value **value)
{
    if (reader->depth == JSON_MAX_DEPTH) {
        failure_raise(reader->failure, "RecursionError", text_of("maximum recursion depth exceeded while calling a Python object"));
        return READ_FAILED;
    }
    reader->offset += strlen(name);
    *value = json_float(reader->arena, strtod(name, NULL));
    return READ_DONE;
}

static enum read_outcome refuse_constant(struct json_reader *reader, const char *name)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "non-finite JSON number: ");
    buffer_add_string(&message, name);
    failure_raise(reader->failure, "ValueError", buffer_text(&message));
    return READ_FAILED;
}

enum read_outcome json_read_scalar(struct json_reader *reader, struct json_value **value)
{
    if (is_digit_at(reader, reader->offset)) {
        return read_number(reader, value);
    }
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (json_reader_has_word(reader, words[i].spelling)) {
            reader->offset += strlen(words[i].spelling);
            *value = json_new(reader->arena, words[i].kind);
            return READ_DONE;
        }
    }
    for (size_t i = 0; i < sizeof constants / sizeof constants[0]; i++) {
        if (json_reader_has_word(reader, constants[i])) {
            return reader->loose ? read_constant(reader, constants[i], value) : refuse_constant(reader, constants[i]);
        }
    }
    return read_number(reader, value);
}
