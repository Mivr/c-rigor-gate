#include "option_integer.h"

#include "buffer.h"
#include "json_read_number.h"
#include "unicode_normal.h"
#include "utf8.h"

static bool is_space(char byte)
{
    return byte == ' ' || (byte >= '\t' && byte <= '\r');
}

static bool is_digit(char byte)
{
    return byte >= '0' && byte <= '9';
}

size_t option_digits_length(const char *value)
{
    struct text input = text_of(value);
    size_t offset = 0;
    while (utf8_valid_length(input, offset) > 0) {
        size_t length = 1;
        if (!unicode_is_decimal(utf8_decode(input, offset, &length))) {
            break;
        }
        offset += length;
    }
    return offset;
}

static char ascii_spelling(unsigned long code_point)
{
    if (code_point < 0x7F) {
        return (char)code_point;
    }
    int digit = unicode_decimal_digit(code_point);
    return unicode_is_space(code_point) ? ' ' : digit < 0 ? '?' : (char)('0' + digit);
}

static struct text to_ascii(struct arena *arena, struct text spelling)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t offset = 0; offset < spelling.length;) {
        size_t length = 1;
        buffer_add_byte(&out, ascii_spelling(utf8_decode(spelling, offset, &length)));
        offset += length;
    }
    return buffer_text(&out);
}

static struct text strip(struct text value)
{
    while (value.length > 0 && is_space(value.bytes[0])) {
        value.bytes++;
        value.length--;
    }
    while (value.length > 0 && is_space(value.bytes[value.length - 1])) {
        value.length--;
    }
    return value;
}

static bool add_digits(struct buffer *out, struct text digits)
{
    bool after_digit = false;
    for (size_t i = 0; i < digits.length; i++) {
        char byte = digits.bytes[i];
        if (!is_digit(byte) && !(byte == '_' && after_digit)) {
            return false;
        }
        after_digit = is_digit(byte);
        if (after_digit) {
            buffer_add_byte(out, byte);
        }
    }
    return after_digit;
}

static struct text without_zeros(struct text digits)
{
    while (digits.length > 1 && digits.bytes[0] == '0') {
        digits.bytes++;
        digits.length--;
    }
    return digits;
}

struct json_value *option_integer(struct arena *arena, struct text spelling)
{
    struct text value = strip(to_ascii(arena, spelling));
    bool has_sign = value.length > 0 && (value.bytes[0] == '-' || value.bytes[0] == '+');
    bool negative = has_sign && value.bytes[0] == '-';
    if (has_sign) {
        value.bytes++;
        value.length--;
    }
    struct buffer digits;
    buffer_start(&digits, arena);
    struct failure ignored;
    failure_clear(&ignored);
    if (!add_digits(&digits, value) || !json_integer_digits_fit(arena, buffer_text(&digits), &ignored)) {
        return NULL;
    }
    struct text magnitude = without_zeros(buffer_text(&digits));
    struct buffer number;
    buffer_start(&number, arena);
    buffer_add_string(&number, negative && !text_is(magnitude, "0") ? "-" : "");
    buffer_add_text(&number, magnitude);
    return json_integer_from_digits(arena, buffer_text(&number));
}
