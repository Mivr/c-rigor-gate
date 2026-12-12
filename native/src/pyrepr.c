#include "pyrepr.h"

#include "float_format.h"
#include "json_write.h"
#include "sha256.h"
#include "unicode_printable.h"
#include "utf8.h"

enum { ECHO_LIMIT = 512, ECHO_PREFIX = 120, ECHO_DIGEST = 16, CONTINUATION_MASK = 0xC0, CONTINUATION = 0x80 };

static bool contains_byte(struct text value, char wanted)
{
    for (size_t i = 0; i < value.length; i++) {
        if (value.bytes[i] == wanted) {
            return true;
        }
    }
    return false;
}

static void add_escaped(struct buffer *out, unsigned long code_point)
{
    if (code_point <= 0xFF) {
        buffer_add_string(out, "\\x");
        buffer_add_hex(out, code_point, 2);
    } else if (code_point <= 0xFFFF) {
        buffer_add_string(out, "\\u");
        buffer_add_hex(out, code_point, 4);
    } else {
        buffer_add_string(out, "\\U");
        buffer_add_hex(out, code_point, 8);
    }
}

static void add_ascii(struct buffer *out, char character, char quote)
{
    if (character == quote || character == '\\') {
        buffer_add_byte(out, '\\');
        buffer_add_byte(out, character);
    } else if (character == '\t') {
        buffer_add_string(out, "\\t");
    } else if (character == '\n') {
        buffer_add_string(out, "\\n");
    } else if (character == '\r') {
        buffer_add_string(out, "\\r");
    } else if (character < ' ' || character == 0x7F) {
        add_escaped(out, (unsigned long)(unsigned char)character);
    } else {
        buffer_add_byte(out, character);
    }
}

static void cap_echo(struct buffer *out, size_t start);

void pyrepr_bytes(struct buffer *out, struct text value)
{
    size_t start = out->length;
    char quote = contains_byte(value, '\'') && !contains_byte(value, '"') ? '"' : '\'';
    buffer_add_byte(out, 'b');
    buffer_add_byte(out, quote);
    for (size_t i = 0; i < value.length; i++) {
        unsigned char byte = (unsigned char)value.bytes[i];
        if (byte < 0x80) {
            add_ascii(out, value.bytes[i], quote);
        } else {
            add_escaped(out, byte);
        }
    }
    buffer_add_byte(out, quote);
    cap_echo(out, start);
}

static size_t plain_run(struct text value, size_t offset)
{
    size_t end = offset;
    while (end < value.length) {
        unsigned char byte = (unsigned char)value.bytes[end];
        if (byte < ' ' || byte >= 0x7F || byte == '\\' || byte == '\'' || byte == '"') {
            break;
        }
        end++;
    }
    return end - offset;
}

static size_t add_special(struct buffer *out, struct text value, size_t offset, char quote)
{
    size_t length = 1;
    unsigned long code_point = utf8_decode(value, offset, &length);
    if (code_point < 0x80) {
        add_ascii(out, (char)code_point, quote);
    } else if (unicode_is_printable(code_point)) {
        buffer_add(out, value.bytes + offset, length);
    } else {
        add_escaped(out, code_point);
    }
    return length;
}

static void add_text(struct buffer *out, struct text value)
{
    char quote = contains_byte(value, '\'') && !contains_byte(value, '"') ? '"' : '\'';
    buffer_add_byte(out, quote);
    size_t offset = 0;
    while (offset < value.length) {
        size_t length = plain_run(value, offset);
        buffer_add(out, value.bytes + offset, length);
        offset += length > 0 ? length : add_special(out, value, offset, quote);
    }
    buffer_add_byte(out, quote);
}

static void add_value(struct buffer *out, const struct json_value *value);

static void add_items(struct buffer *out, const struct json_value *array)
{
    buffer_add_byte(out, '[');
    for (size_t i = 0; i < array->count; i++) {
        buffer_add_string(out, i == 0 ? "" : ", ");
        add_value(out, array->items[i]);
    }
    buffer_add_byte(out, ']');
}

static void add_members(struct buffer *out, const struct json_value *object)
{
    buffer_add_byte(out, '{');
    for (size_t i = 0; i < object->count; i++) {
        buffer_add_string(out, i == 0 ? "" : ", ");
        add_text(out, object->members[i].key);
        buffer_add_string(out, ": ");
        add_value(out, object->members[i].value);
    }
    buffer_add_byte(out, '}');
}

static void add_value(struct buffer *out, const struct json_value *value)
{
    static const char *const constant_names[] = {"None", "False", "True"};
    if (value->kind <= JSON_TRUE) {
        buffer_add_string(out, constant_names[value->kind]);
    } else if (value->kind == JSON_INTEGER) {
        json_add_integer(out, value);
    } else if (value->kind == JSON_FLOAT) {
        float_format_python(out, value->real);
    } else if (value->kind == JSON_STRING) {
        add_text(out, value->string);
    } else if (value->kind == JSON_ARRAY) {
        add_items(out, value);
    } else {
        add_members(out, value);
    }
}

static size_t prefix_end(const struct buffer *out, size_t start)
{
    size_t characters = 0;
    for (size_t i = start; i < out->length; i++) {
        bool begins = ((unsigned char)out->bytes[i] & CONTINUATION_MASK) != CONTINUATION;
        if (begins && characters++ == ECHO_PREFIX) {
            return i;
        }
    }
    return out->length;
}

static void cap_echo(struct buffer *out, size_t start)
{
    size_t whole = out->length - start;
    if (whole <= ECHO_LIMIT) {
        return;
    }
    struct text digest = sha256_text(out->arena, (struct text){out->bytes + start, whole});
    out->length = prefix_end(out, start);
    buffer_add_string(out, "\xe2\x80\xa6 (");
    buffer_add_unsigned(out, whole);
    buffer_add_string(out, " bytes, sha256 ");
    buffer_add(out, digest.bytes, ECHO_DIGEST);
    buffer_add_byte(out, ')');
}

void pyrepr_text(struct buffer *out, struct text value)
{
    size_t start = out->length;
    add_text(out, value);
    cap_echo(out, start);
}

void pyrepr_value(struct buffer *out, const struct json_value *value)
{
    size_t start = out->length;
    add_value(out, value);
    cap_echo(out, start);
}

void pystr_whole(struct buffer *out, const struct json_value *value)
{
    if (value->kind == JSON_STRING) {
        buffer_add_text(out, value->string);
    } else {
        add_value(out, value);
    }
}

void pystr_value(struct buffer *out, const struct json_value *value)
{
    size_t start = out->length;
    pystr_whole(out, value);
    cap_echo(out, start);
}
