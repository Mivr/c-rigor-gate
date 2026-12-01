#include "json_compact.h"

#include "buffer.h"
#include "float_format.h"
#include "utf8.h"

#include <math.h>

enum { INTEGER_DIGITS_LIMIT = 4300 };

static bool add_value(struct buffer *out, const struct json_value *value, struct failure *failure);

static size_t plain_run(struct text value, size_t offset)
{
    size_t end = offset;
    while (end < value.length) {
        unsigned char byte = (unsigned char)value.bytes[end];
        if (byte < ' ' || byte == '"' || byte == '\\') {
            break;
        }
        end++;
    }
    return end - offset;
}

static void add_escape(struct buffer *out, char special)
{
    static const char letters[] = "\"\\\b\f\n\r\t";
    static const char names[] = "\"\\bfnrt";
    for (size_t i = 0; letters[i] != '\0'; i++) {
        if (special == letters[i]) {
            buffer_add_byte(out, '\\');
            buffer_add_byte(out, names[i]);
            return;
        }
    }
    buffer_add_string(out, "\\u");
    buffer_add_hex(out, (unsigned long)(unsigned char)special, 4);
}

static void add_string(struct buffer *out, struct text value)
{
    buffer_add_byte(out, '"');
    size_t offset = 0;
    while (offset < value.length) {
        size_t length = plain_run(value, offset);
        buffer_add(out, value.bytes + offset, length);
        offset += length;
        if (offset < value.length) {
            add_escape(out, value.bytes[offset++]);
        }
    }
    buffer_add_byte(out, '"');
}

static void add_float(struct buffer *out, double number)
{
    if (isnan(number)) {
        buffer_add_string(out, "NaN");
    } else if (isinf(number)) {
        buffer_add_string(out, number > 0.0 ? "Infinity" : "-Infinity");
    } else {
        float_format_python(out, number);
    }
}

static bool add_integer(struct buffer *out, const struct json_value *value, struct failure *failure)
{
    size_t sign = value->digits.length > 0 && value->digits.bytes[0] == '-' ? 1 : 0;
    if (value->digits.length == 0) {
        buffer_add_signed(out, value->integer);
        return true;
    }
    if (value->digits.length - sign > INTEGER_DIGITS_LIMIT) {
        return failure_raise(failure, "ValueError",
                             text_of("Exceeds the limit (4300 digits) for integer string conversion; use sys.set_int_max_str_digits() "
                                     "to increase the limit"));
    }
    buffer_add_text(out, value->digits);
    return true;
}

static bool add_members(struct buffer *out, const struct json_value *container, struct failure *failure)
{
    bool object = container->kind == JSON_OBJECT;
    buffer_add_byte(out, object ? '{' : '[');
    for (size_t i = 0; i < container->count; i++) {
        if (i > 0) {
            buffer_add_byte(out, ',');
        }
        if (object) {
            add_string(out, container->members[i].key);
            buffer_add_byte(out, ':');
        }
        if (!add_value(out, object ? container->members[i].value : container->items[i], failure)) {
            return false;
        }
    }
    buffer_add_byte(out, object ? '}' : ']');
    return true;
}

static bool add_value(struct buffer *out, const struct json_value *value, struct failure *failure)
{
    static const char *const constant_spellings[] = {"null", "false", "true"};
    switch (value->kind) {
    case JSON_INTEGER:
        return add_integer(out, value, failure);
    case JSON_FLOAT:
        add_float(out, value->real);
        return true;
    case JSON_STRING:
        add_string(out, value->string);
        return true;
    case JSON_ARRAY:
    case JSON_OBJECT:
        return add_members(out, value, failure);
    default:
        buffer_add_string(out, constant_spellings[value->kind]);
        return true;
    }
}

bool json_compact_bytes(struct arena *arena, const struct json_value *value, struct text *bytes, struct failure *failure)
{
    struct buffer out;
    buffer_start(&out, arena);
    if (!add_value(&out, value, failure)) {
        return false;
    }
    *bytes = buffer_text(&out);
    return utf8_require_encodable(arena, *bytes, failure);
}
