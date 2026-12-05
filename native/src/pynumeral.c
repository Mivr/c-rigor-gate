#include "pynumeral.h"

#include "buffer.h"
#include "json_read_number.h"
#include "pyrepr.h"
#include "unicode_normal.h"
#include "utf8.h"

enum { SHOWN_CHARACTERS = 200, DECIMAL_BLOCK = 10 };

static bool in_block(unsigned long zero, unsigned long code_point)
{
    return code_point >= zero && code_point - zero < DECIMAL_BLOCK;
}

bool pynumeral_is_digits(struct text value)
{
    unsigned long zero = '0';
    size_t offset = 0;
    while (offset < value.length) {
        size_t length = 1;
        unsigned long code_point = utf8_decode(value, offset, &length);
        if (!in_block(zero, code_point) && !unicode_is_digit(code_point)) {
            return false;
        }
        int digit = in_block(zero, code_point) ? -1 : unicode_decimal_digit(code_point);
        zero = digit < 0 ? zero : code_point - (unsigned long)digit;
        offset += length;
    }
    return value.length > 0;
}

static bool invalid_literal(struct pyaccess access, struct text value)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    pyrepr_text(&message, value);
    struct text shown = buffer_text(&message);
    size_t end = 0;
    for (size_t i = 0; i < SHOWN_CHARACTERS && end < shown.length; i++) {
        size_t length = 1;
        utf8_decode(shown, end, &length);
        end += length;
    }
    shown.length = end;
    struct buffer error;
    buffer_start(&error, access.arena);
    buffer_add_string(&error, "invalid literal for int() with base 10: ");
    buffer_add_text(&error, shown);
    return pyaccess_raise(access, "ValueError", buffer_text(&error));
}

static bool convert(struct text value, struct buffer *converted)
{
    unsigned long zero = '0';
    size_t offset = 0;
    while (offset < value.length) {
        size_t length = 1;
        unsigned long code_point = utf8_decode(value, offset, &length);
        int digit = in_block(zero, code_point) ? (int)(code_point - zero) : unicode_decimal_digit(code_point);
        if (digit < 0) {
            return false;
        }
        zero = code_point - (unsigned long)digit;
        buffer_add_byte(converted, (char)('0' + digit));
        offset += length;
    }
    return true;
}

static bool is_ascii(struct text value)
{
    for (size_t i = 0; i < value.length; i++) {
        if ((unsigned char)value.bytes[i] >= 0x80) {
            return false;
        }
    }
    return true;
}

bool pynumeral_integer(struct pyaccess access, struct text value, struct text *digits)
{
    struct buffer converted;
    buffer_start(&converted, access.arena);
    bool plain = is_ascii(value);
    if (!plain && !convert(value, &converted)) {
        return invalid_literal(access, value);
    }
    *digits = plain ? value : buffer_text(&converted);
    if (!json_integer_digits_fit(access.arena, *digits, access.failure)) {
        return false;
    }
    while (digits->length > 1 && digits->bytes[0] == '0') {
        digits->bytes++;
        digits->length--;
    }
    return true;
}
