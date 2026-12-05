#include "code_text.h"

#include "pytext.h"

#include <string.h>

static bool is_one_of(char byte, const char *set)
{
    return byte != '\0' && strchr(set, byte) != NULL;
}

size_t code_skip_literal(struct text code, size_t offset)
{
    char quote = code.bytes[offset];
    size_t end = offset + 1;
    while (end < code.length && code.bytes[end] != quote) {
        end += code.bytes[end] == '\\' ? 2 : 1;
    }
    return end + 1;
}

static bool opens(struct text code, size_t offset, const char *opening)
{
    return text_starts_with(text_from(code, offset), text_of(opening));
}

static bool skip_block_comment(struct text code, size_t *offset)
{
    size_t end = text_find(code, text_of("*/"), *offset + 2);
    *offset = end + 2;
    return end < code.length;
}

static bool skip_opaque(struct text code, size_t *offset, bool *skipped)
{
    *skipped = true;
    if (is_one_of(code.bytes[*offset], "\"'")) {
        *offset = code_skip_literal(code, *offset);
        return true;
    }
    if (opens(code, *offset, "/*")) {
        return skip_block_comment(code, offset);
    }
    *skipped = false;
    return true;
}

static bool matching_parenthesis(struct text code, size_t offset, size_t *end)
{
    size_t depth = 0;
    while (offset < code.length) {
        bool skipped = false;
        if (!skip_opaque(code, &offset, &skipped)) {
            return false;
        }
        if (skipped) {
            continue;
        }
        char byte = code.bytes[offset++];
        depth += byte == '(' ? 1 : 0;
        if (byte == ')' && --depth == 0) {
            *end = offset;
            return true;
        }
    }
    return false;
}

bool code_call_end(struct text code, size_t name_end, size_t *end)
{
    size_t offset = name_end;
    while (offset < code.length && is_one_of(code.bytes[offset], " \t\n\r")) {
        offset++;
    }
    *end = name_end;
    return offset >= code.length || code.bytes[offset] != '(' || matching_parenthesis(code, offset, end);
}

static bool note_bracket(char *stack, size_t *depth, char byte)
{
    if (byte == '(' || byte == '[') {
        stack[(*depth)++] = byte;
        return true;
    }
    if (byte != ')' && byte != ']') {
        return true;
    }
    if (*depth == 0) {
        return false;
    }
    return stack[--*depth] == (byte == ')' ? '(' : '[');
}

bool code_is_balanced(struct arena *arena, struct text code)
{
    char *stack = arena_allocate(arena, code.length + 1);
    size_t depth = 0;
    size_t offset = 0;
    while (offset < code.length) {
        bool skipped = false;
        if (!skip_opaque(code, &offset, &skipped)) {
            return false;
        }
        if (!skipped && !note_bracket(stack, &depth, code.bytes[offset++])) {
            return false;
        }
    }
    return depth == 0;
}

static size_t skip_space(struct text code, size_t offset)
{
    if (opens(code, offset, "/*")) {
        skip_block_comment(code, &offset);
        return offset < code.length ? offset : code.length;
    }
    if (opens(code, offset, "//")) {
        return text_find(code, text_of("\n"), offset);
    }
    return offset + (is_one_of(code.bytes[offset], " \t\n\r\f\v") ? 1 : 0);
}

static size_t copy_token(struct buffer *out, struct text code, size_t offset)
{
    size_t end = is_one_of(code.bytes[offset], "\"'") ? code_skip_literal(code, offset) : offset + 1;
    size_t copied = end < code.length ? end : code.length;
    buffer_add(out, code.bytes + offset, copied - offset);
    return end;
}

struct text code_normalise(struct arena *arena, struct text code)
{
    struct buffer out;
    buffer_start(&out, arena);
    bool pending = false;
    size_t offset = 0;
    while (offset < code.length) {
        if (opens(code, offset, "\\\n")) {
            offset += 2;
            continue;
        }
        size_t after = skip_space(code, offset);
        if (after > offset) {
            pending = true;
            offset = after;
            continue;
        }
        buffer_add_string(&out, pending && out.length > 0 ? " " : "");
        pending = false;
        offset = copy_token(&out, code, offset);
    }
    return buffer_text(&out);
}
