#include "structure_spelling.h"

#include "buffer.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <stddef.h>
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

enum { NO_PARTNER = -1 };

struct atomic_rewrite {
    struct text spelled;
    ptrdiff_t *partner;
    bool *removed;
    char *out;
    size_t out_length;
    size_t *pending;
    size_t pending_count;
    bool changed;
};

static void pair_parentheses(struct atomic_rewrite *rewrite, size_t *stack)
{
    size_t depth = 0;
    for (size_t offset = 0; offset < rewrite->spelled.length; offset++) {
        char byte = rewrite->spelled.bytes[offset];
        rewrite->partner[offset] = NO_PARTNER;
        if (byte == '(') {
            stack[depth++] = offset;
        } else if (byte == ')' && depth > 0) {
            size_t opening = stack[--depth];
            rewrite->partner[opening] = (ptrdiff_t)offset;
            rewrite->partner[offset] = (ptrdiff_t)opening;
        }
    }
}

static bool atomic_keyword(const struct atomic_rewrite *rewrite, size_t offset)
{
    static const char keyword[] = "_Atomic";
    struct text written = {rewrite->out, rewrite->out_length};
    return rewrite->spelled.length - offset >= 7 && memcmp(rewrite->spelled.bytes + offset, keyword, 7) == 0
        && !after_word(written, rewrite->out_length);
}

static void copy_bytes(struct atomic_rewrite *rewrite, size_t offset, size_t length)
{
    memcpy(rewrite->out + rewrite->out_length, rewrite->spelled.bytes + offset, length);
    rewrite->out_length += length;
}

static size_t open_atomic(struct atomic_rewrite *rewrite, size_t offset)
{
    if (rewrite->partner[offset] == NO_PARTNER) {
        copy_bytes(rewrite, offset, rewrite->spelled.length - offset);
        return rewrite->spelled.length;
    }
    rewrite->out_length = rewrite->pending[--rewrite->pending_count];
    rewrite->out[rewrite->out_length++] = ' ';
    rewrite->removed[offset] = true;
    rewrite->changed = true;
    return offset + 1;
}

static bool closes_atomic(const struct atomic_rewrite *rewrite, size_t offset)
{
    ptrdiff_t opening = rewrite->partner[offset];
    return rewrite->spelled.bytes[offset] == ')' && opening != NO_PARTNER && rewrite->removed[opening];
}

static size_t rewrite_step(struct atomic_rewrite *rewrite, size_t offset)
{
    if (rewrite->spelled.bytes[offset] == '(' && rewrite->pending_count > 0) {
        return open_atomic(rewrite, offset);
    }
    if (closes_atomic(rewrite, offset)) {
        rewrite->out[rewrite->out_length++] = ' ';
        return offset + 1;
    }
    if (atomic_keyword(rewrite, offset)) {
        rewrite->pending[rewrite->pending_count++] = rewrite->out_length;
        copy_bytes(rewrite, offset, 7);
        return offset + 7;
    }
    size_t length = 1;
    unsigned long code_point = utf8_decode(rewrite->spelled, offset, &length);
    rewrite->pending_count = unicode_is_space(code_point) ? rewrite->pending_count : 0;
    copy_bytes(rewrite, offset, length);
    return offset + length;
}

static bool mentions_atomic(struct text spelled)
{
    for (size_t offset = 0; offset + 7 <= spelled.length; offset++) {
        if (spelled.bytes[offset] == '_' && memcmp(spelled.bytes + offset, "_Atomic", 7) == 0) {
            return true;
        }
    }
    return false;
}

struct text spelling_without_atomic(struct arena *arena, struct text spelled)
{
    if (!mentions_atomic(spelled)) {
        return spelled;
    }
    size_t length = spelled.length;
    struct atomic_rewrite rewrite = {spelled, arena_allocate(arena, length * sizeof(ptrdiff_t)), arena_allocate(arena, length),
                                     arena_allocate(arena, length), 0, arena_allocate(arena, length * sizeof(size_t)), 0, false};
    memset(rewrite.removed, 0, length);
    pair_parentheses(&rewrite, rewrite.pending);
    size_t offset = 0;
    while (offset < length) {
        offset = rewrite_step(&rewrite, offset);
    }
    return rewrite.changed ? (struct text){rewrite.out, rewrite.out_length} : spelled;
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
