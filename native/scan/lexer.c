#include "lexer.h"

#include "pytext.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

void lexer_open(struct lexer *lexer, struct arena *arena, struct text source)
{
    memset(lexer, 0, sizeof *lexer);
    lexer->source = logical_text_of(arena, source);
    line_state_start(&lexer->state);
}

static char byte_at(const struct lexer *lexer, size_t offset)
{
    return offset < lexer->source.characters.length ? lexer->source.characters.bytes[offset] : '\0';
}

static bool ended_at(const struct lexer *lexer, size_t offset, char stop)
{
    return offset >= lexer->source.characters.length || byte_at(lexer, offset) == '\n' || byte_at(lexer, offset) == stop;
}

static size_t line_end(const struct lexer *lexer)
{
    return text_find(lexer->source.characters, text_of("\n"), lexer->offset);
}

static size_t literal_end(const struct lexer *lexer)
{
    char quote = byte_at(lexer, lexer->offset);
    size_t end = lexer->offset + 1;
    while (!ended_at(lexer, end, quote)) {
        bool escapes = byte_at(lexer, end) == '\\' && !ended_at(lexer, end + 1, '\n');
        end += escapes ? 2 : 1;
    }
    return end < lexer->source.characters.length && byte_at(lexer, end) == quote ? end + 1 : end;
}

static size_t header_name_end(const struct lexer *lexer)
{
    size_t end = lexer->offset;
    while (!ended_at(lexer, end, '>')) {
        end++;
    }
    return end;
}

static bool ends_directive_name(const struct lexer *lexer)
{
    size_t length = 0;
    unsigned long code_point = utf8_decode(lexer->source.characters, lexer->offset, &length);
    bool names_on = code_point == '_' || code_point == '$' || unicode_is_alnum(code_point);
    return (lexer->last == 'r' || lexer->last == 'g') && !names_on && line_state_is_raw(&lexer->state);
}

static enum piece_kind comment_piece(const struct lexer *lexer, size_t *end)
{
    if (byte_at(lexer, lexer->offset + 1) == '/') {
        *end = line_end(lexer);
        return PIECE_COMMENT;
    }
    size_t length = lexer->source.characters.length;
    size_t closing = text_find(lexer->source.characters, text_of("*/"), lexer->offset + 2);
    *end = closing == length ? length : closing + 2;
    return closing == length ? PIECE_OPEN_COMMENT : PIECE_COMMENT;
}

static enum piece_kind code_piece(const struct lexer *lexer, size_t *end)
{
    size_t length = 0;
    utf8_decode(lexer->source.characters, lexer->offset, &length);
    bool header_name = byte_at(lexer, lexer->offset) == '<' && line_state_takes_header_name(&lexer->state);
    *end = header_name ? header_name_end(lexer) : lexer->offset + length;
    return PIECE_CODE;
}

static enum piece_kind next_piece(const struct lexer *lexer, size_t *end)
{
    char first = byte_at(lexer, lexer->offset);
    char second = byte_at(lexer, lexer->offset + 1);
    if (first == '\n') {
        *end = lexer->offset + 1;
        return PIECE_NEWLINE;
    }
    if (ends_directive_name(lexer)) {
        *end = line_end(lexer);
        return PIECE_RAW;
    }
    if (first == '/' && (second == '/' || second == '*')) {
        return comment_piece(lexer, end);
    }
    if (first == '"' || first == '\'') {
        *end = literal_end(lexer);
        return PIECE_LITERAL;
    }
    return code_piece(lexer, end);
}

static void read_piece(struct lexer *lexer, enum piece_kind kind, size_t end)
{
    if (kind == PIECE_NEWLINE) {
        line_state_start(&lexer->state);
        lexer->last = '\0';
    } else if (kind == PIECE_COMMENT || kind == PIECE_OPEN_COMMENT) {
        line_state_read(&lexer->state, ' ');
        lexer->last = ' ';
    } else {
        size_t offset = lexer->offset;
        while (offset < end) {
            size_t length = 0;
            line_state_read(&lexer->state, utf8_decode(lexer->source.characters, offset, &length));
            offset += length;
        }
        lexer->last = end > lexer->offset ? byte_at(lexer, end - 1) : lexer->last;
    }
    lexer->offset = end;
}

static size_t line_of_offset(struct lexer *lexer)
{
    const size_t *starts = lexer->source.line_starts.items;
    while (lexer->line < lexer->source.line_starts.count && starts[lexer->line] <= lexer->offset) {
        lexer->line++;
    }
    return lexer->line;
}

bool lexer_next(struct lexer *lexer, struct piece *piece)
{
    if (lexer->offset >= lexer->source.characters.length) {
        return false;
    }
    size_t start = lexer->offset;
    size_t end = start;
    piece->line = line_of_offset(lexer);
    piece->kind = next_piece(lexer, &end);
    read_piece(lexer, piece->kind, end);
    while (piece->kind == PIECE_CODE && lexer->offset < lexer->source.characters.length &&
           next_piece(lexer, &end) == PIECE_CODE) {
        read_piece(lexer, PIECE_CODE, end);
    }
    piece->text = text_slice(lexer->source.characters, start, lexer->offset);
    return true;
}

struct line_builder {
    struct work work;
    struct list *lines;
    struct buffer current;
    size_t start;
};

static bool fail_open_comment(struct work work, size_t line)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "line ");
    buffer_add_unsigned(&message, line);
    buffer_add_string(&message, ": a block comment that never ends");
    return work_fail(work, "LexError", &message);
}

static void end_line(struct line_builder *builder)
{
    struct logical_line *logical = list_add(builder->work.arena, builder->lines, sizeof *logical);
    logical->line = builder->start;
    logical->text = buffer_text(&builder->current);
    buffer_start(&builder->current, builder->work.arena);
    builder->start = 0;
}

static bool take_piece(struct line_builder *builder, const struct piece *piece)
{
    builder->start = builder->start == 0 ? piece->line : builder->start;
    if (piece->kind == PIECE_OPEN_COMMENT) {
        return fail_open_comment(builder->work, piece->line);
    }
    if (piece->kind == PIECE_NEWLINE) {
        end_line(builder);
    } else {
        buffer_add_text(&builder->current, piece->kind == PIECE_COMMENT ? text_of(" ") : piece->text);
    }
    return true;
}

bool logical_lines(struct work work, struct text source, struct list *lines)
{
    struct line_builder builder = {.work = work, .lines = lines};
    struct lexer lexer;
    struct piece piece;
    lexer_open(&lexer, work.arena, source);
    buffer_start(&builder.current, work.arena);
    while (lexer_next(&lexer, &piece)) {
        if (!take_piece(&builder, &piece)) {
            return false;
        }
    }
    if (builder.start != 0) {
        end_line(&builder);
    }
    return true;
}
