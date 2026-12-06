#ifndef RIGOR_SCAN_NAMES_H
#define RIGOR_SCAN_NAMES_H

#include "work.h"

#include <stdint.h>

enum name_class {
    NAME_IDENTIFIER = 1 << 0,
    NAME_KEYWORD = 1 << 1,
    NAME_LABEL = 1 << 2,
    NAME_WATCHED = 1 << 3,
    NAME_EXTENSION = 1 << 4,
    NAME_ATTRIBUTE = 1 << 5,
    NAME_AGGREGATE = 1 << 6,
    NAME_NOT_DECLARATOR = 1 << 7,
    NAME_CALL_PREVIOUS = 1 << 8,
    NAME_DECLARATOR_END = 1 << 9,
    NAME_SIZEOF_LIKE = 1 << 10,
    NAME_OPERATOR_PAIR = 1 << 11,
    NAME_TYPE_WORD = 1 << 12,
    NAME_STATEMENT_HEAD = 1 << 13,
    NAME_BEFORE_VALUE = 1 << 14,
    NAME_AFTER_VALUE = 1 << 15,
    NAME_NOT_BEFORE_ARRAY = 1 << 16,
    NAME_NOT_IN_A_MACRO = 1 << 17,
    NAME_OPERAND_START = 1 << 18,
    NAME_STATEMENT_WORD = 1 << 19,
    NAME_NOT_A_CALL = 1 << 20,
    NAME_NOT_A_DECLARATION = 1 << 21,
    NAME_RESERVED = 1 << 22
};

enum fixed_name {
    NAME_NONE,
    NAME_OPEN_PARENTHESIS,
    NAME_CLOSE_PARENTHESIS,
    NAME_OPEN_BRACKET,
    NAME_CLOSE_BRACKET,
    NAME_OPEN_BRACE,
    NAME_CLOSE_BRACE,
    NAME_BOTH_BRACES,
    NAME_SEMICOLON,
    NAME_COMMA,
    NAME_EQUALS,
    NAME_STAR,
    NAME_AMPERSAND,
    NAME_ARROW,
    NAME_DOT,
    NAME_STATIC,
    NAME_EXTERN,
    NAME_TYPEDEF,
    NAME_ENUM,
    NAME_VOID,
    NAME_RETURN,
    NAME_SIZEOF,
    NAME_ELSE,
    NAME_DO,
    NAME_ASM,
    NAME_ASM_PREFIX,
    NAME_ASM_BOTH,
    NAME_EXTENSION_MARK,
    NAME_GUARD_CALL,
    NAME_STATIC_BRACKET,
    NAME_LOGICAL_AND,
    FIXED_NAME_COUNT
};

struct name {
    struct text spelling;
    uint64_t hash;
    unsigned classes;
};

struct names {
    struct arena *arena;
    struct list entries;
    unsigned *slots;
    size_t slot_count;
    uint64_t seed;
};

void names_open(struct names *names, struct arena *arena);
void names_copy(struct names *copy, const struct names *names, struct arena *arena);
unsigned names_add(struct names *names, struct text spelling);
unsigned names_find(const struct names *names, struct text spelling);
unsigned names_add_joined(struct names *names, const char *prefix, struct text spelling);
struct text names_spelling(const struct names *names, unsigned name);
unsigned names_classes(const struct names *names, unsigned name);
bool names_is(const struct names *names, unsigned name, unsigned classes);
bool names_is_plain_identifier(const struct names *names, unsigned name);
bool names_is_declarable(const struct names *names, unsigned name);

#endif
