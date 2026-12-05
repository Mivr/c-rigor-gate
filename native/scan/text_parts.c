#define _POSIX_C_SOURCE 200809L

#include "pytext.h"

#include <string.h>

struct text text_slice(struct text value, size_t start, size_t end)
{
    struct text part = {value.bytes + start, end - start};
    return part;
}

struct text text_from(struct text value, size_t start)
{
    return text_slice(value, start, value.length);
}

size_t text_find(struct text value, struct text wanted, size_t start)
{
    size_t offset = start;
    while (offset + wanted.length <= value.length) {
        const char *found = memchr(value.bytes + offset, wanted.bytes[0], value.length - wanted.length + 1 - offset);
        if (found == NULL) {
            return value.length;
        }
        offset = (size_t)(found - value.bytes);
        if (memcmp(found, wanted.bytes, wanted.length) == 0) {
            return offset;
        }
        offset++;
    }
    return value.length;
}

bool text_contains(struct text value, const char *wanted)
{
    return text_find(value, text_of(wanted), 0) < value.length;
}

struct text text_concat(struct arena *arena, struct text left, struct text right)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, left);
    buffer_add_text(&out, right);
    return buffer_text(&out);
}

struct text text_replace_all(struct arena *arena, struct text value, struct text wanted, struct text replacement)
{
    size_t found = text_find(value, wanted, 0);
    if (found == value.length) {
        return value;
    }
    struct buffer out;
    buffer_start(&out, arena);
    size_t start = 0;
    while (found < value.length) {
        buffer_add(&out, value.bytes + start, found - start);
        buffer_add_text(&out, replacement);
        start = found + wanted.length;
        found = text_find(value, wanted, start);
    }
    buffer_add(&out, value.bytes + start, value.length - start);
    return buffer_text(&out);
}
