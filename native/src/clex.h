#ifndef RIGOR_CLEX_H
#define RIGOR_CLEX_H

#include "arena.h"
#include "text.h"

#include <stdint.h>

struct clex_chars {
    uint32_t *points;
    size_t *lines;
    size_t count;
};

enum { CLEX_STATES = 256, CLEX_WORDS = 4, CLEX_MOVES = 8 };

enum clex_test { CLEX_TEST_CHAR, CLEX_TEST_BLANK, CLEX_TEST_HEX, CLEX_TEST_BRACED };

struct clex_move {
    enum clex_test test;
    uint32_t wanted;
    size_t target;
};

struct clex_state {
    struct clex_move moves[CLEX_MOVES];
    size_t move_count;
    size_t epsilon;
};

struct clex_nfa {
    struct clex_state *states;
    size_t count;
    size_t line_start;
    size_t word_start;
    size_t raw_end;
    size_t directive_end;
    size_t has_end;
};

struct clex_set {
    uint64_t bits[CLEX_WORDS];
};

enum clex_kind { CLEX_NEWLINE, CLEX_RAW, CLEX_COMMENT, CLEX_OPEN, CLEX_LITERAL, CLEX_CODE };

struct clex_piece {
    enum clex_kind kind;
    const uint32_t *points;
    size_t count;
    size_t line;
};

struct clex_reader {
    const struct clex_nfa *nfa;
    struct clex_chars chars;
    struct clex_set state;
    uint32_t last;
    size_t index;
};

struct clex_refusal {
    size_t line;
    const char *rule;
    const char *why;
};

struct clex_refusals {
    struct clex_refusal *items;
    size_t count;
    bool open;
    size_t open_line;
};

struct clex_chars clex_logical_chars(struct arena *arena, struct text bytes);
bool clex_is_blank(uint32_t point);
bool clex_is_word(uint32_t point);
bool clex_is_hex(uint32_t point);
bool clex_is_name_start(uint32_t point);
bool clex_is_name(uint32_t point);
void clex_build(struct arena *arena, struct clex_nfa *nfa);
struct clex_set clex_start(const struct clex_nfa *nfa);
void clex_step(const struct clex_nfa *nfa, struct clex_set *set, uint32_t point);
bool clex_has(const struct clex_set *set, size_t state);
void clex_open(struct clex_reader *reader, struct arena *arena, const struct clex_nfa *nfa, struct text bytes);
bool clex_next(struct clex_reader *reader, struct clex_piece *piece);
size_t clex_space_end(const uint32_t *points, size_t count, size_t offset);
size_t clex_hash_end(const uint32_t *points, size_t count, size_t offset);
void clex_source_refusals(struct arena *arena, struct text bytes, struct clex_refusals *found);

#endif
