#ifndef RIGOR_SCAN_TOKENS_H
#define RIGOR_SCAN_TOKENS_H

#include "names.h"

enum token_kind { TOKEN_STRING, TOKEN_CHARACTER, TOKEN_IDENTIFIER, TOKEN_NUMBER, TOKEN_PUNCTUATOR };

struct token {
    enum token_kind kind;
    unsigned name;
};

struct token_reader {
    struct names *names;
    struct text line;
    size_t offset;
    size_t unclosed_string;
    size_t unclosed_character;
};

void tokens_open(struct token_reader *reader, struct names *names, struct text line);
bool tokens_next(struct token_reader *reader, struct token *token);
struct list tokens_list(struct names *names, struct text line);
size_t identifier_length(struct text value, size_t start);
size_t word_bytes(struct text value, size_t start);

#endif
