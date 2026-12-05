#include "clex.h"

size_t clex_hash_end(const uint32_t *points, size_t count, size_t offset)
{
    if (offset < count && points[offset] == '#') {
        return offset + 1;
    }
    return offset + 1 < count && points[offset] == '%' && points[offset + 1] == ':' ? offset + 2 : 0;
}

static size_t hex_escape(const uint32_t *points, size_t count, size_t offset, size_t digits)
{
    size_t found = 0;
    while (found < digits && offset + 2 + found < count && clex_is_hex(points[offset + 2 + found])) {
        found++;
    }
    return found == digits ? digits + 2 : 0;
}

static size_t braced_escape(const uint32_t *points, size_t count, size_t offset)
{
    if (offset + 2 >= count || points[offset + 2] != '{') {
        return 0;
    }
    size_t close = offset + 3;
    while (close < count && points[close] != '}' && points[close] != '\n') {
        close++;
    }
    return close < count && points[close] == '}' ? close - offset + 1 : 0;
}

static size_t escape_length(const uint32_t *points, size_t count, size_t offset)
{
    uint32_t kind = offset + 1 < count && points[offset] == '\\' ? points[offset + 1] : 0;
    size_t length = kind == 'u' ? hex_escape(points, count, offset, 4) : kind == 'U' ? hex_escape(points, count, offset, 8) : 0;
    if (length == 0 && (kind == 'u' || kind == 'N')) {
        length = braced_escape(points, count, offset);
    }
    return length;
}

size_t clex_space_end(const uint32_t *points, size_t count, size_t offset)
{
    while (offset < count) {
        size_t unit = clex_is_blank(points[offset]) ? 1 : escape_length(points, count, offset);
        if (unit == 0) {
            return offset;
        }
        offset += unit;
    }
    return offset;
}

