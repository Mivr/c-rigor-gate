#include "buffer.h"

#include "utf8.h"

#include <string.h>

enum { BUFFER_FIRST_CAPACITY = 64, DECIMAL_DIGITS_CAPACITY = 24 };

void buffer_start(struct buffer *buffer, struct arena *arena)
{
    buffer->arena = arena;
    buffer->bytes = NULL;
    buffer->length = 0;
    buffer->capacity = 0;
}

static void reserve(struct buffer *buffer, size_t extra)
{
    if (buffer->capacity - buffer->length > extra) {
        return;
    }
    size_t capacity = buffer->capacity == 0 ? BUFFER_FIRST_CAPACITY : buffer->capacity * 2;
    while (capacity - buffer->length <= extra) {
        capacity *= 2;
    }
    if (buffer->capacity > 0 && arena_resize(buffer->arena, buffer->bytes, buffer->capacity, capacity)) {
        buffer->capacity = capacity;
        return;
    }
    char *bytes = arena_allocate(buffer->arena, capacity);
    if (buffer->length > 0) {
        memcpy(bytes, buffer->bytes, buffer->length);
    }
    buffer->bytes = bytes;
    buffer->capacity = capacity;
}

void buffer_add(struct buffer *buffer, const char *bytes, size_t length)
{
    reserve(buffer, length);
    if (length > 0) {
        memcpy(buffer->bytes + buffer->length, bytes, length);
    }
    buffer->length += length;
    buffer->bytes[buffer->length] = '\0';
}

void buffer_add_text(struct buffer *buffer, struct text value)
{
    buffer_add(buffer, value.bytes, value.length);
}

void buffer_add_string(struct buffer *buffer, const char *zero_terminated)
{
    buffer_add(buffer, zero_terminated, strlen(zero_terminated));
}

void buffer_add_byte(struct buffer *buffer, char byte)
{
    reserve(buffer, 1);
    buffer->bytes[buffer->length++] = byte;
    buffer->bytes[buffer->length] = '\0';
}

void buffer_add_padded(struct buffer *buffer, struct text value, size_t width)
{
    buffer_add_text(buffer, value);
    for (size_t i = value.length; i < width; i++) {
        buffer_add_byte(buffer, ' ');
    }
}

void buffer_add_unsigned(struct buffer *buffer, unsigned long long number)
{
    char digits[DECIMAL_DIGITS_CAPACITY];
    size_t start = sizeof digits;
    do {
        digits[--start] = (char)('0' + number % 10);
        number /= 10;
    } while (number > 0);
    buffer_add(buffer, digits + start, sizeof digits - start);
}

void buffer_add_signed(struct buffer *buffer, long long number)
{
    if (number < 0) {
        buffer_add_byte(buffer, '-');
        buffer_add_unsigned(buffer, 0ULL - (unsigned long long)number);
        return;
    }
    buffer_add_unsigned(buffer, (unsigned long long)number);
}

void buffer_add_hex(struct buffer *buffer, unsigned long number, int digits)
{
    static const char hex_digits[] = "0123456789abcdef";
    char *cursor = buffer_reserve(buffer, (size_t)digits);
    for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) {
        *cursor++ = hex_digits[(number >> shift) & 0xFu];
    }
    buffer_commit(buffer, (size_t)digits);
}

void buffer_add_code_point(struct buffer *buffer, unsigned long code_point)
{
    char encoded[4];
    buffer_add(buffer, encoded, utf8_encode(code_point, encoded));
}

char *buffer_reserve(struct buffer *buffer, size_t extra)
{
    reserve(buffer, extra);
    return buffer->bytes + buffer->length;
}

void buffer_commit(struct buffer *buffer, size_t count)
{
    buffer->length += count;
    buffer->bytes[buffer->length] = '\0';
}

void buffer_trim(struct buffer *buffer)
{
    if (buffer->capacity > 0 && arena_resize(buffer->arena, buffer->bytes, buffer->capacity, buffer->length + 1)) {
        buffer->capacity = buffer->length + 1;
    }
}

struct text buffer_text(const struct buffer *buffer)
{
    struct text value = {buffer->bytes == NULL ? "" : buffer->bytes, buffer->length};
    return value;
}

struct text buffer_wrapped(struct arena *arena, const char *before, struct text middle, const char *after)
{
    struct buffer joined;
    buffer_start(&joined, arena);
    buffer_add_string(&joined, before);
    buffer_add_text(&joined, middle);
    buffer_add_string(&joined, after);
    return buffer_text(&joined);
}
