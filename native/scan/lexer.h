#ifndef RIGOR_SCAN_LEXER_H
#define RIGOR_SCAN_LEXER_H

#include "line_state.h"
#include "logical_text.h"

enum piece_kind { PIECE_CODE, PIECE_RAW, PIECE_LITERAL, PIECE_COMMENT, PIECE_OPEN_COMMENT, PIECE_NEWLINE };

struct piece {
    enum piece_kind kind;
    struct text text;
    size_t line;
};

struct lexer {
    struct logical_text source;
    size_t offset;
    size_t line;
    struct line_state state;
    char last;
};

struct logical_line {
    size_t line;
    struct text text;
};

void lexer_open(struct lexer *lexer, struct arena *arena, struct text source);
bool lexer_next(struct lexer *lexer, struct piece *piece);
bool logical_lines(struct work work, struct text source, struct list *lines);

#endif
