#include "logical_text.h"

#include "pytext.h"

#include <string.h>

struct joiner {
    struct arena *arena;
    struct text source;
    size_t offset;
    struct buffer out;
    struct list line_starts;
};

static char trigraph_meaning(struct text source, size_t offset)
{
    static const char letters[] = "=/'()!<>-";
    static const char meanings[] = "#\\^[]|{}~";
    if (offset + 2 >= source.length || source.bytes[offset] != '?' || source.bytes[offset + 1] != '?') {
        return '\0';
    }
    char letter = source.bytes[offset + 2];
    const char *found = letter == '\0' ? NULL : strchr(letters, letter);
    return found == NULL ? '\0' : meanings[found - letters];
}

static char read_character(struct text source, size_t *offset)
{
    char meaning = trigraph_meaning(source, *offset);
    if (meaning != '\0') {
        *offset += 3;
        return meaning;
    }
    char letter = source.bytes[(*offset)++];
    if (letter != '\r') {
        return letter;
    }
    *offset += *offset < source.length && source.bytes[*offset] == '\n' ? 1 : 0;
    return '\n';
}

static void start_line(struct joiner *joiner)
{
    size_t *start = list_add(joiner->arena, &joiner->line_starts, sizeof *start);
    *start = joiner->out.length;
}

static bool is_splice_space(struct text source, size_t offset)
{
    return offset < source.length && source.bytes[offset] != '\0' && strchr(" \t\v\f", source.bytes[offset]) != NULL;
}

static bool skip_splice(struct joiner *joiner)
{
    size_t ahead = joiner->offset;
    while (is_splice_space(joiner->source, ahead)) {
        ahead++;
    }
    if (ahead >= joiner->source.length || read_character(joiner->source, &ahead) != '\n') {
        return false;
    }
    joiner->offset = ahead;
    start_line(joiner);
    return true;
}

static struct text without_byte_order_mark(struct text source)
{
    return text_starts_with(source, text_of("\xEF\xBB\xBF")) ? text_from(source, 3) : source;
}

struct logical_text logical_text_of(struct arena *arena, struct text source)
{
    struct joiner joiner = {.arena = arena, .source = without_byte_order_mark(source)};
    buffer_start(&joiner.out, arena);
    buffer_reserve(&joiner.out, joiner.source.length);
    buffer_commit(&joiner.out, 0);
    start_line(&joiner);
    while (joiner.offset < joiner.source.length) {
        char letter = read_character(joiner.source, &joiner.offset);
        if (letter == '\\' && skip_splice(&joiner)) {
            continue;
        }
        buffer_add_byte(&joiner.out, letter);
        if (letter == '\n') {
            start_line(&joiner);
        }
    }
    struct logical_text text = {buffer_text(&joiner.out), joiner.line_starts};
    return text;
}
