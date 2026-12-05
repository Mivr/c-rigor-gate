#include "clex.h"

#include "unicode_normal.h"
#include "utf8.h"

struct points {
    uint32_t *items;
    size_t count;
};

static struct points decoded(struct arena *arena, struct text bytes)
{
    struct points found = {arena_allocate(arena, (bytes.length + 1) * sizeof *found.items), 0};
    size_t offset = 0;
    while (offset < bytes.length) {
        size_t length = utf8_valid_length(bytes, offset);
        if (length > 0) {
            found.items[found.count++] = (uint32_t)utf8_decode(bytes, offset, &length);
        } else {
            length = utf8_invalid_length(bytes, offset);
            found.items[found.count++] = 0xFFFD;
        }
        offset += length;
    }
    return found;
}

static struct points without_returns(struct points input)
{
    size_t first = input.count > 0 && input.items[0] == 0xFEFF ? 1 : 0;
    struct points found = {input.items, 0};
    for (size_t i = first; i < input.count; i++) {
        uint32_t point = input.items[i];
        if (point == '\r' && i + 1 < input.count && input.items[i + 1] == '\n') {
            continue;
        }
        found.items[found.count++] = point == '\r' ? '\n' : point;
    }
    return found;
}

static uint32_t trigraph(const struct points *input, size_t index)
{
    static const char sources[] = "=/'()!<>-";
    static const char targets[] = "#\\^[]|{}~";
    if (index + 2 >= input->count || input->items[index] != '?' || input->items[index + 1] != '?') {
        return 0;
    }
    for (size_t i = 0; sources[i] != '\0'; i++) {
        if (input->items[index + 2] == (uint32_t)(unsigned char)sources[i]) {
            return (uint32_t)(unsigned char)targets[i];
        }
    }
    return 0;
}

static struct clex_chars with_trigraphs(struct arena *arena, struct points input)
{
    struct clex_chars chars = {arena_allocate(arena, (input.count + 1) * sizeof *chars.points),
                               arena_allocate(arena, (input.count + 1) * sizeof *chars.lines), 0};
    size_t line = 1;
    size_t index = 0;
    while (index < input.count) {
        uint32_t replaced = trigraph(&input, index);
        uint32_t point = replaced != 0 ? replaced : input.items[index];
        index += replaced != 0 ? 3 : 1;
        chars.points[chars.count] = point;
        chars.lines[chars.count++] = line;
        line += point == '\n' ? 1 : 0;
    }
    return chars;
}

static bool splice_space(uint32_t point)
{
    return point == ' ' || point == '\t' || point == '\v' || point == '\f';
}

static size_t splice_end(const struct clex_chars *chars, size_t index)
{
    if (chars->points[index] != '\\') {
        return 0;
    }
    size_t ahead = index + 1;
    while (ahead < chars->count && splice_space(chars->points[ahead])) {
        ahead++;
    }
    return ahead < chars->count && chars->points[ahead] == '\n' ? ahead + 1 : 0;
}

struct clex_chars clex_logical_chars(struct arena *arena, struct text bytes)
{
    struct clex_chars chars = with_trigraphs(arena, without_returns(decoded(arena, bytes)));
    size_t written = 0;
    size_t index = 0;
    while (index < chars.count) {
        size_t end = splice_end(&chars, index);
        if (end != 0) {
            index = end;
            continue;
        }
        chars.points[written] = chars.points[index];
        chars.lines[written++] = chars.lines[index];
        index++;
    }
    chars.count = written;
    return chars;
}

bool clex_is_blank(uint32_t point)
{
    return (point != '\n' && utf8_is_python_space(point)) || point == 0 || point == 0x180E;
}

bool clex_is_word(uint32_t point)
{
    return point == '_' || unicode_is_alnum(point);
}

bool clex_is_hex(uint32_t point)
{
    return (point >= '0' && point <= '9') || (point >= 'a' && point <= 'f') || (point >= 'A' && point <= 'F');
}

bool clex_is_name_start(uint32_t point)
{
    return (point >= 'a' && point <= 'z') || (point >= 'A' && point <= 'Z') || point == '_';
}

bool clex_is_name(uint32_t point)
{
    return clex_is_name_start(point) || (point >= '0' && point <= '9');
}
