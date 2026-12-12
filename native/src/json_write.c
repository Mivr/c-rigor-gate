#include "json_write.h"

#include "float_format.h"
#include "utf8.h"

#include <math.h>
#include <stdlib.h>

enum { ENCODER_DEPTH = 9997, SORT_KEY_DEPTH = 4, ESCAPED_RUN = 1024, LONGEST_ESCAPE = 12, SMALL_OBJECT = 16 };

static bool write_value(struct buffer *out, const struct json_value *value, size_t depth, struct failure *failure);

static char *put_unit(char *cursor, unsigned long unit)
{
    static const char hex_digits[] = "0123456789abcdef";
    *cursor++ = '\\';
    *cursor++ = 'u';
    for (int shift = 12; shift >= 0; shift -= 4) {
        *cursor++ = hex_digits[(unit >> shift) & 0xFu];
    }
    return cursor;
}

static char *put_wide(char *cursor, unsigned long code_point)
{
    if (code_point < 0x10000) {
        return put_unit(cursor, code_point);
    }
    unsigned long reduced = code_point - 0x10000;
    return put_unit(put_unit(cursor, 0xD800 | (reduced >> 10)), 0xDC00 | (reduced & 0x3FF));
}

static char *put_ascii(char *cursor, char byte)
{
    static const char letters[] = "\"\\\b\f\n\r\t";
    static const char escapes[] = "\"\\bfnrt";
    if (byte >= ' ' && byte <= '~' && byte != '"' && byte != '\\') {
        *cursor++ = byte;
        return cursor;
    }
    for (size_t i = 0; letters[i] != '\0'; i++) {
        if (byte == letters[i]) {
            *cursor++ = '\\';
            *cursor++ = escapes[i];
            return cursor;
        }
    }
    return put_unit(cursor, (unsigned char)byte);
}

static size_t plain_length(struct text value, size_t start)
{
    size_t offset = start;
    while (offset < value.length && value.bytes[offset] >= ' ' && value.bytes[offset] <= '~' && value.bytes[offset] != '"' &&
           value.bytes[offset] != '\\') {
        offset++;
    }
    return offset - start;
}

static size_t add_escaped(struct buffer *out, struct text value, size_t offset)
{
    char *start = buffer_reserve(out, ESCAPED_RUN + LONGEST_ESCAPE);
    char *cursor = start;
    while (offset < value.length && cursor - start < ESCAPED_RUN) {
        size_t length = 1;
        if ((value.bytes[offset] & 0x80) == 0) {
            cursor = put_ascii(cursor, value.bytes[offset]);
        } else {
            cursor = put_wide(cursor, utf8_decode(value, offset, &length));
        }
        offset += length;
    }
    buffer_commit(out, (size_t)(cursor - start));
    return offset;
}

static void add_string(struct buffer *out, struct text value)
{
    buffer_add_byte(out, '"');
    size_t offset = 0;
    while (offset < value.length) {
        size_t plain = plain_length(value, offset);
        buffer_add(out, value.bytes + offset, plain);
        offset += plain;
        if (offset < value.length) {
            offset = add_escaped(out, value, offset);
        }
    }
    buffer_add_byte(out, '"');
}

static bool add_float(struct buffer *out, double number, struct failure *failure)
{
    if (isfinite(number)) {
        float_format_python(out, number);
        return true;
    }
    if (failure == NULL) {
        buffer_add_string(out, isnan(number) ? "NaN" : number < 0 ? "-Infinity" : "Infinity");
        return true;
    }
    struct buffer message;
    buffer_start(&message, out->arena);
    buffer_add_string(&message, "Out of range float values are not JSON compliant: ");
    float_format_python(&message, number);
    return failure_raise(failure, "ValueError", buffer_text(&message));
}

static bool add_items(struct buffer *out, const struct json_value *array, size_t depth, struct failure *failure)
{
    buffer_add_byte(out, '[');
    for (size_t i = 0; i < array->count; i++) {
        if (i > 0) {
            buffer_add_byte(out, ',');
        }
        if (!write_value(out, array->items[i], depth, failure)) {
            return false;
        }
    }
    buffer_add_byte(out, ']');
    return true;
}

static int compare_members(const void *left, const void *right)
{
    const struct json_member *const *first = left;
    const struct json_member *const *second = right;
    return text_compare((*first)->key, (*second)->key);
}

static const struct json_member **sorted_members(struct arena *arena, const struct json_value *object)
{
    const struct json_member **sorted = arena_allocate(arena, (object->count + 1) * sizeof *sorted);
    bool in_order = true;
    for (size_t i = 0; i < object->count; i++) {
        sorted[i] = &object->members[i];
        in_order = in_order && (i == 0 || compare_members(&sorted[i - 1], &sorted[i]) <= 0);
    }
    if (!in_order) {
        qsort(sorted, object->count, sizeof *sorted, compare_members);
    }
    return sorted;
}

static void order_small(const struct json_value *object, unsigned char *order)
{
    for (size_t i = 0; i < object->count; i++) {
        size_t place = i;
        while (place > 0 && text_compare(object->members[order[place - 1]].key, object->members[i].key) > 0) {
            order[place] = order[place - 1];
            place--;
        }
        order[place] = (unsigned char)i;
    }
}

static bool add_member(struct buffer *out, const struct json_member *member, size_t depth, struct failure *failure)
{
    add_string(out, member->key);
    buffer_add_byte(out, ':');
    return write_value(out, member->value, depth, failure);
}

static bool add_members(struct buffer *out, const struct json_value *object, size_t depth, struct failure *failure)
{
    unsigned char order[SMALL_OBJECT];
    const struct json_member **sorted = object->count > SMALL_OBJECT ? sorted_members(out->arena, object) : NULL;
    if (sorted == NULL) {
        order_small(object, order);
    }
    buffer_add_byte(out, '{');
    for (size_t i = 0; i < object->count; i++) {
        const struct json_member *member = sorted != NULL ? sorted[i] : &object->members[order[i]];
        buffer_add_string(out, i == 0 ? "" : ",");
        if (!add_member(out, member, depth, failure)) {
            return false;
        }
    }
    buffer_add_byte(out, '}');
    return true;
}

void json_add_integer(struct buffer *out, const struct json_value *value)
{
    if (value->digits.length > 0) {
        buffer_add_text(out, value->digits);
    } else {
        buffer_add_signed(out, value->integer);
    }
}

static bool add_container(struct buffer *out, const struct json_value *container, size_t depth, struct failure *failure)
{
    if (depth >= ENCODER_DEPTH) {
        return failure != NULL && failure_raise(failure, "RecursionError", text_of("maximum recursion depth exceeded while encoding a JSON object"));
    }
    return container->kind == JSON_ARRAY ? add_items(out, container, depth + 1, failure) : add_members(out, container, depth + 1, failure);
}

static bool write_value(struct buffer *out, const struct json_value *value, size_t depth, struct failure *failure)
{
    static const char *const constant_spellings[] = {"null", "false", "true"};
    if (value->kind <= JSON_TRUE) {
        buffer_add_string(out, constant_spellings[value->kind]);
    } else if (value->kind == JSON_INTEGER) {
        json_add_integer(out, value);
    } else if (value->kind == JSON_FLOAT) {
        return add_float(out, value->real, failure);
    } else if (value->kind == JSON_STRING) {
        add_string(out, value->string);
    } else {
        return add_container(out, value, depth, failure);
    }
    return true;
}

bool json_write_canonical(struct buffer *out, const struct json_value *value, struct failure *failure)
{
    return write_value(out, value, 0, failure);
}

static bool canonical_bytes(struct buffer *out, const struct json_value *value, size_t depth, struct failure *failure)
{
    bool written = write_value(out, value, depth, failure);
    buffer_add_byte(out, '\n');
    return written;
}

bool json_canonical_bytes(struct arena *arena, const struct json_value *value, struct text *bytes, struct failure *failure)
{
    struct buffer out;
    buffer_start(&out, arena);
    bool written = canonical_bytes(&out, value, 0, failure);
    *bytes = buffer_text(&out);
    return written;
}

bool json_add_sort_key(struct buffer *out, const struct json_value *value, struct failure *failure)
{
    return canonical_bytes(out, value, SORT_KEY_DEPTH, failure);
}

bool json_add_canonical(struct buffer *out, const struct json_value *value, struct failure *failure)
{
    return canonical_bytes(out, value, 0, failure);
}
