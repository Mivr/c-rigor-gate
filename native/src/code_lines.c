#include "code_lines.h"

struct line_tally {
    const struct clex_chars *chars;
    size_t last_line;
    size_t counted;
};

static bool holds_code(const struct clex_piece *piece, size_t offset)
{
    if (piece->kind == CLEX_LITERAL) {
        return true;
    }
    return piece->kind != CLEX_NEWLINE && piece->kind != CLEX_COMMENT && piece->kind != CLEX_OPEN &&
           !clex_is_blank(piece->points[offset]);
}

static void tally_piece(struct line_tally *tally, const struct clex_piece *piece)
{
    size_t first = (size_t)(piece->points - tally->chars->points);
    for (size_t offset = 0; offset < piece->count; offset++) {
        size_t line = tally->chars->lines[first + offset];
        if (line != tally->last_line && holds_code(piece, offset)) {
            tally->last_line = line;
            tally->counted++;
        }
    }
}

size_t code_lines_count(struct arena *arena, const struct clex_nfa *lexer, struct text source)
{
    struct clex_reader reader;
    struct clex_piece piece;
    clex_open(&reader, arena, lexer, source);
    struct line_tally tally = {&reader.chars, 0, 0};
    while (clex_next(&reader, &piece)) {
        tally_piece(&tally, &piece);
    }
    return tally.counted;
}
