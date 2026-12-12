#include "pyrepr.h"

#include "float_format.h"
#include "json_write.h"
#include "utf8.h"

#include <limits.h>

struct code_point_range {
    unsigned long first;
    unsigned long last;
};

static const struct code_point_range hidden_ranges[] = {
    {0x80, 0xA0},       {0xAD, 0xAD},
    {0x1680, 0x1680},   {0x2000, 0x200A},   {0x202F, 0x202F},   {0x205F, 0x205F},   {0x3000, 0x3000},
    {0x34F, 0x34F},     {0x61C, 0x61C},     {0x115F, 0x1160},   {0x17B4, 0x17B5},   {0x180B, 0x180F},   {0x200B, 0x200F},
    {0x202A, 0x202E},   {0x2060, 0x206F},   {0x3164, 0x3164},   {0xFE00, 0xFE0F},   {0xFEFF, 0xFEFF},   {0xFFA0, 0xFFA0},
    {0xFFF0, 0xFFFB},   {0x1BCA0, 0x1BCA3}, {0x1D173, 0x1D17A}, {0xE0000, 0xE0FFF},
    {0x2028, 0x2029},
    {0xD800, 0xDFFF},   {0xFDD0, 0xFDEF},   {0x110000, ULONG_MAX},
};

static bool is_noncharacter_pair(unsigned long code_point)
{
    return (code_point & 0xFFFEUL) == 0xFFFEUL;
}

static bool is_hidden(unsigned long code_point)
{
    for (size_t index = 0; index < sizeof hidden_ranges / sizeof hidden_ranges[0]; index++) {
        if (code_point >= hidden_ranges[index].first && code_point <= hidden_ranges[index].last) {
            return true;
        }
    }
    return is_noncharacter_pair(code_point);
}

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

void pyrepr_bytes(struct buffer *out, struct text value)
{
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
    } else if (!is_hidden(code_point)) {
        buffer_add(out, value.bytes + offset, length);
    } else {
        add_escaped(out, code_point);
    }
    return length;
}

void pyrepr_text(struct buffer *out, struct text value)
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

static void add_items(struct buffer *out, const struct json_value *array)
{
    buffer_add_byte(out, '[');
    for (size_t i = 0; i < array->count; i++) {
        buffer_add_string(out, i == 0 ? "" : ", ");
        pyrepr_value(out, array->items[i]);
    }
    buffer_add_byte(out, ']');
}

static void add_members(struct buffer *out, const struct json_value *object)
{
    buffer_add_byte(out, '{');
    for (size_t i = 0; i < object->count; i++) {
        buffer_add_string(out, i == 0 ? "" : ", ");
        pyrepr_text(out, object->members[i].key);
        buffer_add_string(out, ": ");
        pyrepr_value(out, object->members[i].value);
    }
    buffer_add_byte(out, '}');
}

void pyrepr_value(struct buffer *out, const struct json_value *value)
{
    static const char *const constant_names[] = {"None", "False", "True"};
    if (value->kind <= JSON_TRUE) {
        buffer_add_string(out, constant_names[value->kind]);
    } else if (value->kind == JSON_INTEGER) {
        json_add_integer(out, value);
    } else if (value->kind == JSON_FLOAT) {
        float_format_python(out, value->real);
    } else if (value->kind == JSON_STRING) {
        pyrepr_text(out, value->string);
    } else if (value->kind == JSON_ARRAY) {
        add_items(out, value);
    } else {
        add_members(out, value);
    }
}

void pystr_value(struct buffer *out, const struct json_value *value)
{
    if (value->kind == JSON_STRING) {
        buffer_add_text(out, value->string);
    } else {
        pyrepr_value(out, value);
    }
}
