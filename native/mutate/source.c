#include "source.h"

#include "pytext.h"

#include <string.h>

void source_open(struct arena *arena, struct text data, struct source *source)
{
    *source = (struct source){.data = data};
    for (size_t i = 0; i < data.length; i++) {
        if (data.bytes[i] == '\n') {
            size_t *newline = list_add(arena, &source->newlines, sizeof *newline);
            *newline = i;
        }
    }
}

size_t source_line_at(const struct source *source, size_t offset)
{
    const size_t *newlines = source->newlines.items;
    size_t low = 0;
    size_t high = source->newlines.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (newlines[middle] < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low + 1;
}

struct text source_slice(const struct source *source, struct span span)
{
    size_t end = span.end < source->data.length ? span.end : source->data.length;
    return span.begin < end ? text_slice(source->data, span.begin, end) : text_of("");
}

bool source_has(const struct source *source, size_t offset, struct text token)
{
    return offset <= source->data.length && text_starts_with(text_from(source->data, offset), token);
}

static size_t skip_comment(const struct source *source, size_t offset, size_t stop)
{
    bool block = source->data.bytes[offset + 1] == '*';
    struct text closing = text_of(block ? "*/" : "\n");
    size_t end = text_find(source->data, closing, offset + 2);
    if (end == source->data.length || (block && end + closing.length > stop)) {
        return stop;
    }
    return end + closing.length;
}

size_t source_skip_blank(const struct source *source, size_t offset, size_t stop)
{
    while (offset < stop && offset < source->data.length) {
        if (strchr(" \t\n\r\f\v", source->data.bytes[offset]) != NULL && source->data.bytes[offset] != '\0') {
            offset++;
        } else if (source_has(source, offset, text_of("\\\n"))) {
            offset += 2;
        } else if (source_has(source, offset, text_of("/*")) || source_has(source, offset, text_of("//"))) {
            offset = skip_comment(source, offset, stop);
        } else {
            break;
        }
    }
    return offset;
}

struct span source_token_between(const struct source *source, size_t start, size_t stop, struct text token)
{
    size_t offset = source_skip_blank(source, start, stop);
    struct span found = {source_has(source, offset, token) && offset + token.length <= stop, offset, offset + token.length};
    found.known = found.known && source_skip_blank(source, found.end, stop) == stop;
    return found;
}

static bool is_identifier_byte(char byte, bool is_first)
{
    bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || byte == '_';
    return letter || (!is_first && byte >= '0' && byte <= '9');
}

struct text source_identifier(const struct source *source, size_t offset)
{
    size_t end = offset;
    while (end < source->data.length && is_identifier_byte(source->data.bytes[end], end == offset)) {
        end++;
    }
    return source_slice(source, (struct span){true, offset, end});
}
