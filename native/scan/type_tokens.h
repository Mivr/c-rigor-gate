#ifndef RIGOR_SCAN_TYPE_TOKENS_H
#define RIGOR_SCAN_TYPE_TOKENS_H

#include "names.h"

struct type_tokens {
    unsigned *items;
    size_t count;
    bool known;
};

enum type_word {
    WORD_UNSIGNED,
    WORD_SIGNED,
    WORD_SHORT,
    WORD_LONG,
    WORD_INT,
    WORD_CHAR,
    INTEGER_WORD_COUNT,
    WORD_CONST = INTEGER_WORD_COUNT,
    WORD_VOLATILE,
    WORD_RESTRICT,
    WORD_RESTRICT_PREFIX,
    WORD_RESTRICT_BOTH,
    WORD_ATOMIC,
    WORD_VOID,
    WORD_FLOAT,
    WORD_DOUBLE,
    WORD_BOOL,
    WORD_COMPLEX,
    WORD_STRUCT,
    WORD_UNION,
    WORD_ENUM,
    WORD_INT128,
    WORD_VARIADIC_LIST,
    TYPE_WORD_COUNT
};

enum type_mark {
    MARK_OPEN_PARENTHESIS,
    MARK_CLOSE_PARENTHESIS,
    MARK_OPEN_BRACKET,
    MARK_CLOSE_BRACKET,
    MARK_STAR,
    MARK_UNNAMED,
    TYPE_MARK_COUNT
};

struct type_vocabulary {
    struct names *names;
    unsigned words[TYPE_WORD_COUNT];
    unsigned marks[TYPE_MARK_COUNT];
};

void type_vocabulary_open(struct type_vocabulary *vocabulary, struct names *names);
bool type_has_unnamed(struct text type);
struct text type_without_unnamed(struct arena *arena, struct text type);
struct text type_without_attributes(struct arena *arena, struct text type);
struct type_tokens type_split(const struct type_vocabulary *vocabulary, struct arena *arena, struct text type);
struct type_tokens type_unify(const struct type_vocabulary *vocabulary, struct arena *arena, const struct type_tokens *tokens);
bool is_type_word(const struct type_vocabulary *vocabulary, unsigned token);
bool starts_alphabetic(struct text spelling);
bool is_number_token(const struct type_vocabulary *vocabulary, unsigned token);
bool is_mark(const struct type_vocabulary *vocabulary, unsigned token, enum type_mark mark);
size_t find_mark(const struct type_vocabulary *vocabulary, const struct type_tokens *tokens, enum type_mark mark);
struct text tokens_joined(const struct type_vocabulary *vocabulary, struct arena *arena, const struct type_tokens *tokens);

#endif
