#include "clex.h"

#include "unicode_normal.h"

static size_t line_end(const struct clex_chars *chars, size_t index)
{
    while (index < chars->count && chars->points[index] != '\n') {
        index++;
    }
    return index;
}

static size_t literal_end(const struct clex_chars *chars, size_t index)
{
    uint32_t quote = chars->points[index++];
    while (index < chars->count && chars->points[index] != quote && chars->points[index] != '\n') {
        bool escaped = chars->points[index] == '\\' && index + 1 < chars->count && chars->points[index + 1] != '\n';
        index += escaped ? 2 : 1;
    }
    return index < chars->count && chars->points[index] == quote ? index + 1 : index;
}

static size_t comment_end(const struct clex_chars *chars, size_t index)
{
    size_t end = index + 2;
    while (end + 1 < chars->count && !(chars->points[end] == '*' && chars->points[end + 1] == '/')) {
        end++;
    }
    return end + 1 < chars->count ? end + 2 : 0;
}

static size_t header_end(const struct clex_chars *chars, size_t index)
{
    while (index < chars->count && chars->points[index] != '>' && chars->points[index] != '\n') {
        index++;
    }
    return index;
}

static bool starts_raw(const struct clex_reader *reader, uint32_t point)
{
    bool joined = point == '_' || point == '$' || unicode_is_alnum(point);
    return (reader->last == 'r' || reader->last == 'g') && !joined && clex_has(&reader->state, reader->nfa->raw_end);
}

static bool starts_header(const struct clex_reader *reader)
{
    return clex_has(&reader->state, reader->nfa->directive_end) || clex_has(&reader->state, reader->nfa->has_end);
}

static enum clex_kind comment_piece(const struct clex_chars *chars, size_t index, size_t *end)
{
    bool line = chars->points[index + 1] == '/';
    *end = line ? line_end(chars, index) : comment_end(chars, index);
    return *end == 0 ? CLEX_OPEN : CLEX_COMMENT;
}

static enum clex_kind code_piece(const struct clex_reader *reader, size_t index, size_t *end)
{
    uint32_t point = reader->chars.points[index];
    if (point == '<' && starts_header(reader)) {
        *end = header_end(&reader->chars, index);
    } else if (point == '"' || point == '\'') {
        *end = literal_end(&reader->chars, index);
        return CLEX_LITERAL;
    }
    return CLEX_CODE;
}

static enum clex_kind piece(const struct clex_reader *reader, size_t index, size_t *end)
{
    const struct clex_chars *chars = &reader->chars;
    uint32_t point = chars->points[index];
    uint32_t next = index + 1 < chars->count ? chars->points[index + 1] : 0;
    *end = index + 1;
    if (point == '\n') {
        return CLEX_NEWLINE;
    }
    if (starts_raw(reader, point)) {
        *end = line_end(chars, index);
        return CLEX_RAW;
    }
    if (point == '/' && (next == '/' || next == '*')) {
        return comment_piece(chars, index, end);
    }
    return code_piece(reader, index, end);
}

static void read_point(struct clex_reader *reader, uint32_t point)
{
    clex_step(reader->nfa, &reader->state, point);
    reader->last = point;
}

static void read_piece(struct clex_reader *reader, const struct clex_piece *found)
{
    if (found->kind == CLEX_NEWLINE) {
        reader->state = clex_start(reader->nfa);
        reader->last = 0;
    } else if (found->kind == CLEX_COMMENT || found->kind == CLEX_OPEN) {
        read_point(reader, ' ');
    } else {
        for (size_t i = 0; i < found->count; i++) {
            read_point(reader, found->points[i]);
        }
    }
}

void clex_open(struct clex_reader *reader, struct arena *arena, const struct clex_nfa *nfa, struct text bytes)
{
    reader->nfa = nfa;
    reader->chars = clex_logical_chars(arena, bytes);
    reader->state = clex_start(nfa);
    reader->last = 0;
    reader->index = 0;
}

bool clex_next(struct clex_reader *reader, struct clex_piece *found)
{
    if (reader->index >= reader->chars.count) {
        return false;
    }
    size_t end = 0;
    found->kind = piece(reader, reader->index, &end);
    end = found->kind == CLEX_OPEN ? reader->chars.count : end;
    found->points = reader->chars.points + reader->index;
    found->count = end - reader->index;
    found->line = reader->chars.lines[reader->index];
    reader->index = end;
    read_piece(reader, found);
    return true;
}
