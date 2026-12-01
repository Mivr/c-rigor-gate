#include "decoupling_scan.h"

#include "decoupling_strip.h"
#include "utf8.h"

#include <string.h>

static const char include_word[] = "include";

static struct text encoded(struct arena *arena, const uint32_t *points, size_t count)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < count; i++) {
        buffer_add_code_point(&out, points[i]);
    }
    buffer_trim(&out);
    return buffer_text(&out);
}

static bool spelled(const struct stripped_line *line, size_t offset, const char *word)
{
    for (size_t i = 0; word[i] != '\0'; i++) {
        if (offset + i >= line->count || line->points[offset + i] != (uint32_t)(unsigned char)word[i]) {
            return false;
        }
    }
    return true;
}

static size_t operand_start(const struct stripped_line *line)
{
    size_t directive = stripped_directive(line);
    if (directive == 0 || !spelled(line, directive, include_word)) {
        return 0;
    }
    size_t open = clex_space_end(line->points, line->count, directive + sizeof include_word - 1);
    return open < line->count && (line->points[open] == '"' || line->points[open] == '<') ? open + 1 : 0;
}

static bool include_operand(struct arena *arena, const struct stripped_line *line, struct text *operand)
{
    size_t start = operand_start(line);
    if (start == 0) {
        return false;
    }
    uint32_t closing = line->points[start - 1] == '"' ? '"' : '>';
    size_t end = start;
    while (end < line->count && line->points[end] != closing) {
        end++;
    }
    if (end == line->count || end == start) {
        return false;
    }
    *operand = encoded(arena, line->points + start, end - start);
    return true;
}

struct text_list decoupling_includes(struct arena *arena, const struct clex_nfa *nfa, struct text source)
{
    struct arena scratch;
    struct buffer found;
    struct text operand;
    struct stripped_line line = {NULL, 0, 0};
    arena_open(&scratch);
    buffer_start(&found, arena);
    struct stripped text = decoupling_strip(&scratch, nfa, source, true);
    while (stripped_next_line(&text, &line)) {
        if (include_operand(arena, &line, &operand)) {
            buffer_add(&found, (const char *)&operand, sizeof operand);
        }
    }
    arena_close(&scratch);
    return (struct text_list){(struct text *)(void *)found.bytes, found.length / sizeof operand};
}

static void add_ascii(struct buffer *names, const uint32_t *points, size_t count)
{
    char *name = arena_allocate(names->arena, count);
    for (size_t i = 0; i < count; i++) {
        name[i] = (char)points[i];
    }
    struct text added = {name, count};
    buffer_add(names, (const char *)&added, sizeof added);
}

void decoupling_identifiers(const struct clex_nfa *nfa, struct text source, struct buffer *names)
{
    struct arena scratch;
    arena_open(&scratch);
    struct stripped text = decoupling_strip(&scratch, nfa, source, false);
    size_t offset = 0;
    while (offset < text.count) {
        size_t end = offset;
        while (clex_is_name_start(text.points[offset]) && end < text.count && clex_is_name(text.points[end])) {
            end++;
        }
        if (end > offset) {
            add_ascii(names, text.points + offset, end - offset);
        }
        offset = end > offset ? end : offset + 1;
    }
    arena_close(&scratch);
}

struct declaration_reader {
    struct arena *arena;
    struct buffer found;
    struct buffer tokens;
    size_t start;
    size_t depth;
    bool body;
    bool after_parenthesis;
};

static void add_declaration(struct declaration_reader *reader, size_t line, const struct buffer *tokens)
{
    struct source_declaration added = {line, {arena_copy(reader->arena, tokens->bytes, tokens->length), tokens->length}};
    buffer_add(&reader->found, (const char *)&added, sizeof added);
}

static void close_declaration(struct declaration_reader *reader)
{
    if (reader->tokens.length > 0) {
        add_declaration(reader, reader->start, &reader->tokens);
    }
    reader->tokens.length = 0;
    reader->body = false;
}

static size_t quoted_end(const struct stripped_line *line, size_t offset)
{
    uint32_t quote = line->points[offset];
    size_t end = offset + 1;
    while (end < line->count && line->points[end] != quote) {
        end += line->points[end] == '\\' ? 2 : 1;
    }
    return end < line->count ? end + 1 : offset + 1;
}

static size_t token_end(const struct stripped_line *line, size_t offset)
{
    uint32_t point = line->points[offset];
    if (point == '"' || point == '\'') {
        return quoted_end(line, offset);
    }
    size_t end = offset + 1;
    bool number = point >= '0' && point <= '9';
    while ((number || clex_is_name_start(point)) && end < line->count &&
           (clex_is_name(line->points[end]) || (number && line->points[end] == '.'))) {
        end++;
    }
    return end;
}

static void add_words(struct buffer *out, const uint32_t *points, size_t count)
{
    bool blank = false;
    for (size_t i = 0; i < count; i++) {
        bool space = utf8_is_python_space(points[i]);
        if (!space) {
            buffer_add(out, " ", blank ? 1 : 0);
            buffer_add_code_point(out, points[i]);
        }
        blank = space;
    }
}

static void add_directive(struct declaration_reader *reader, const struct stripped_line *line, size_t start)
{
    buffer_add_string(&reader->tokens, "# ");
    size_t offset = start;
    while (offset < line->count && utf8_is_python_space(line->points[offset])) {
        offset++;
    }
    add_words(&reader->tokens, line->points + offset, line->count - offset);
    add_declaration(reader, line->number, &reader->tokens);
    reader->tokens.length = 0;
}

static void add_bracket(struct declaration_reader *reader, uint32_t bracket)
{
    if (bracket == '}' || bracket == ')') {
        reader->depth -= reader->depth > 0 ? 1 : 0;
        return;
    }
    reader->body = reader->body || (bracket == '{' && reader->depth == 0 && reader->after_parenthesis);
    reader->depth++;
}

static bool ends_declaration(const struct declaration_reader *reader, uint32_t single)
{
    return reader->depth == 0 && (single == ';' || (single == '}' && reader->body));
}

static void add_token(struct declaration_reader *reader, const uint32_t *points, size_t count)
{
    uint32_t single = count == 1 ? points[0] : 0;
    if (single == '{' || single == '(' || single == '}' || single == ')') {
        add_bracket(reader, single);
    }
    buffer_add(&reader->tokens, " ", reader->tokens.length > 0 ? 1 : 0);
    for (size_t i = 0; i < count; i++) {
        buffer_add_code_point(&reader->tokens, points[i]);
    }
    reader->after_parenthesis = single == ')';
    if (ends_declaration(reader, single)) {
        close_declaration(reader);
    }
}

static void read_line(struct declaration_reader *reader, const struct stripped_line *line)
{
    size_t offset = 0;
    size_t directive = reader->depth == 0 && reader->tokens.length == 0 ? stripped_directive(line) : 0;
    if (directive != 0) {
        add_directive(reader, line, directive);
        return;
    }
    while (offset < line->count) {
        if (utf8_is_python_space(line->points[offset])) {
            offset++;
            continue;
        }
        reader->start = reader->tokens.length == 0 ? line->number : reader->start;
        size_t end = token_end(line, offset);
        add_token(reader, line->points + offset, end - offset);
        offset = end;
    }
}

struct source_declarations decoupling_declarations(struct arena *arena, const struct clex_nfa *nfa, struct text source)
{
    struct arena scratch;
    struct declaration_reader reader;
    struct stripped_line line = {NULL, 0, 0};
    memset(&reader, 0, sizeof reader);
    arena_open(&scratch);
    reader.arena = arena;
    buffer_start(&reader.found, arena);
    buffer_start(&reader.tokens, &scratch);
    struct stripped text = decoupling_strip(&scratch, nfa, source, true);
    while (stripped_next_line(&text, &line)) {
        read_line(&reader, &line);
    }
    close_declaration(&reader);
    arena_close(&scratch);
    return (struct source_declarations){(struct source_declaration *)(void *)reader.found.bytes,
                                        reader.found.length / sizeof(struct source_declaration)};
}

bool decoupling_defined_name(struct text declaration, struct text *name)
{
    static const char *const words[] = {"# define ", "# undef "};
    for (size_t i = 0; i < 2; i++) {
        struct text word = text_of(words[i]);
        if (!text_starts_with(declaration, word)) {
            continue;
        }
        size_t end = word.length;
        while (end < declaration.length && clex_is_name((unsigned char)declaration.bytes[end])) {
            end++;
        }
        *name = (struct text){declaration.bytes + word.length, end - word.length};
        return end > word.length && clex_is_name_start((unsigned char)name->bytes[0]);
    }
    return false;
}
