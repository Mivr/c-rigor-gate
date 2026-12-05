#include "structure_spelling.h"

#include "buffer.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

static const char *const qualifier_names[] = {"const", "volatile", "restrict", "__restrict", "__restrict__", "_Atomic"};

static bool word_start(char byte)
{
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || byte == '_';
}

static bool word_byte(char byte)
{
    return word_start(byte) || (byte >= '0' && byte <= '9');
}

static bool qualifier(struct text word)
{
    for (size_t i = 0; i < 6; i++) {
        if (text_is(word, qualifier_names[i])) {
            return true;
        }
    }
    return false;
}

size_t spelling_words(struct text spelled, struct text *words, size_t capacity)
{
    size_t count = 0;
    size_t offset = 0;
    while (offset < spelled.length) {
        if (!word_start(spelled.bytes[offset])) {
            offset++;
            continue;
        }
        size_t start = offset;
        while (offset < spelled.length && word_byte(spelled.bytes[offset])) {
            offset++;
        }
        struct text word = {spelled.bytes + start, offset - start};
        if (!qualifier(word) && count < capacity) {
            words[count] = word;
        }
        count += qualifier(word) ? 0 : 1;
    }
    return count;
}

struct text spelling_without_arrays(struct arena *arena, struct text spelled)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    size_t offset = 0;
    while (offset < spelled.length) {
        const char *close = spelled.bytes[offset] == '[' ? memchr(spelled.bytes + offset, ']', spelled.length - offset) : NULL;
        if (close == NULL) {
            buffer_add_byte(&out, spelled.bytes[offset++]);
            continue;
        }
        buffer_add_byte(&out, ' ');
        offset = (size_t)(close - spelled.bytes) + 1;
    }
    return buffer_text(&out);
}

static bool after_word(struct text spelled, size_t offset)
{
    if (offset == 0) {
        return false;
    }
    size_t start = offset - 1;
    while (start > 0 && ((unsigned char)spelled.bytes[start] & 0xC0) == 0x80) {
        start--;
    }
    size_t length = 1;
    unsigned long code_point = utf8_decode(spelled, start, &length);
    return code_point == '_' || unicode_is_alnum(code_point);
}

static size_t atomic_open(struct text spelled, size_t offset)
{
    static const char keyword[] = "_Atomic";
    if (spelled.length - offset < 7 || memcmp(spelled.bytes + offset, keyword, 7) != 0 || after_word(spelled, offset)) {
        return 0;
    }
    size_t end = offset + 7;
    size_t length = 1;
    while (end < spelled.length && unicode_is_space(utf8_decode(spelled, end, &length))) {
        end += length;
    }
    return end < spelled.length && spelled.bytes[end] == '(' ? end + 1 : 0;
}

static size_t atomic_close(struct text spelled, size_t end)
{
    size_t depth = 1;
    while (end < spelled.length && depth > 0) {
        depth += spelled.bytes[end] == '(' ? 1 : 0;
        depth -= spelled.bytes[end] == ')' ? 1 : 0;
        end++;
    }
    return depth > 0 ? 0 : end;
}

static bool next_atomic(struct text spelled, size_t *start, size_t *open)
{
    while (*start < spelled.length) {
        *open = atomic_open(spelled, *start);
        if (*open != 0) {
            return true;
        }
        *start += 1;
    }
    return false;
}

static size_t drop_parentheses(char *bytes, struct text spelled, size_t start, size_t open)
{
    size_t end = atomic_close(spelled, open);
    if (end == 0) {
        return 0;
    }
    size_t inside = end - 1 - open;
    bytes[start] = ' ';
    memmove(bytes + start + 1, bytes + open, inside);
    bytes[start + 1 + inside] = ' ';
    memmove(bytes + start + 2 + inside, bytes + end, spelled.length - end);
    return start + 2 + inside + spelled.length - end;
}

static size_t keyword_before(const char *bytes, size_t start)
{
    size_t offset = start;
    while (offset > 0 && bytes[offset] != '_') {
        offset--;
    }
    return bytes[offset] == '_' ? offset : start;
}

struct text spelling_without_atomic(struct arena *arena, struct text spelled)
{
    size_t start = 0;
    size_t open = 0;
    char *bytes = NULL;
    while (next_atomic(spelled, &start, &open)) {
        bytes = bytes == NULL ? arena_copy(arena, spelled.bytes, spelled.length) : bytes;
        size_t length = drop_parentheses(bytes, spelled, start, open);
        if (length == 0) {
            break;
        }
        spelled = (struct text){bytes, length};
        start = keyword_before(bytes, start);
    }
    return spelled;
}

bool spelling_has(struct text spelled, char byte)
{
    return spelled.length > 0 && memchr(spelled.bytes, byte, spelled.length) != NULL;
}

struct text spelling_strip(struct text value, bool right)
{
    size_t length = 1;
    while (value.length > 0 && utf8_is_python_space(utf8_decode(value, 0, &length))) {
        value.bytes += length;
        value.length -= length;
    }
    while (right && value.length > 0) {
        size_t start = value.length - 1;
        while (start > 0 && ((unsigned char)value.bytes[start] & 0xC0) == 0x80) {
            start--;
        }
        if (!utf8_is_python_space(utf8_decode(value, start, &length))) {
            break;
        }
        value.length = start;
    }
    return value;
}
