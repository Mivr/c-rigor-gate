#include "pysplit.h"

static bool wide_break(const char *bytes, size_t length, size_t *width)
{
    const unsigned char *found = (const unsigned char *)bytes;
    if (length >= 2 && found[0] == 0xC2 && found[1] == 0x85) {
        *width = 2;
        return true;
    }
    *width = 3;
    return length >= 3 && found[0] == 0xE2 && found[1] == 0x80 && (found[2] == 0xA8 || found[2] == 0xA9);
}

static bool ends_line(const char *bytes, size_t length, size_t *width)
{
    unsigned char first = (unsigned char)bytes[0];
    if (first >= 0x80) {
        return wide_break(bytes, length, width);
    }
    *width = first == '\r' && length >= 2 && bytes[1] == '\n' ? 2 : 1;
    return (first >= '\n' && first <= '\r') || (first >= 0x1C && first <= 0x1E);
}

bool pysplit_next_line(struct text *rest, struct text *line)
{
    size_t width = 0;
    size_t end = 0;
    if (rest->length == 0) {
        return false;
    }
    while (end < rest->length && !ends_line(rest->bytes + end, rest->length - end, &width)) {
        end++;
        width = 0;
    }
    width = end < rest->length ? width : 0;
    line->bytes = rest->bytes;
    line->length = end;
    rest->bytes += end + width;
    rest->length -= end + width;
    return true;
}
