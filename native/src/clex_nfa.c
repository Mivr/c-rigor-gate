#include "clex.h"

#include <string.h>

static const size_t no_state = (size_t)-1;

static size_t fresh(struct clex_nfa *nfa)
{
    struct clex_state *state = &nfa->states[nfa->count];
    state->move_count = 0;
    state->epsilon = no_state;
    return nfa->count++;
}

static void move(struct clex_nfa *nfa, size_t from, struct clex_move how)
{
    struct clex_state *state = &nfa->states[from];
    state->moves[state->move_count++] = how;
}

static void move_char(struct clex_nfa *nfa, size_t from, char wanted, size_t target)
{
    struct clex_move how = {CLEX_TEST_CHAR, (uint32_t)(unsigned char)wanted, target};
    move(nfa, from, how);
}

static void move_test(struct clex_nfa *nfa, size_t from, enum clex_test test, size_t target)
{
    struct clex_move how = {test, 0, target};
    move(nfa, from, how);
}

static void word(struct clex_nfa *nfa, size_t from, const char *spelled, size_t target)
{
    size_t length = strlen(spelled);
    for (size_t i = 0; i < length; i++) {
        size_t next = i + 1 == length ? target : fresh(nfa);
        move_char(nfa, from, spelled[i], next);
        from = next;
    }
}

static void hex_run(struct clex_nfa *nfa, size_t from, size_t digits, size_t hub)
{
    for (size_t i = 0; i < digits; i++) {
        size_t next = i + 1 == digits ? hub : fresh(nfa);
        move_test(nfa, from, CLEX_TEST_HEX, next);
        from = next;
    }
}

static size_t space(struct clex_nfa *nfa)
{
    size_t hub = fresh(nfa);
    size_t backslash = fresh(nfa);
    size_t short_name = fresh(nfa);
    size_t long_name = fresh(nfa);
    size_t named = fresh(nfa);
    size_t braced = fresh(nfa);
    move_test(nfa, hub, CLEX_TEST_BLANK, hub);
    move_char(nfa, hub, '\\', backslash);
    move_char(nfa, backslash, 'u', short_name);
    move_char(nfa, backslash, 'U', long_name);
    move_char(nfa, backslash, 'N', named);
    hex_run(nfa, short_name, 4, hub);
    hex_run(nfa, long_name, 8, hub);
    move_char(nfa, short_name, '{', braced);
    move_char(nfa, named, '{', braced);
    move_test(nfa, braced, CLEX_TEST_BRACED, braced);
    move_char(nfa, braced, '}', hub);
    return hub;
}

static size_t then(struct clex_nfa *nfa, size_t hub)
{
    size_t next = fresh(nfa);
    nfa->states[hub].epsilon = next;
    return next;
}

static void pragma(struct clex_nfa *nfa, size_t names, size_t header)
{
    size_t after_pragma = space(nfa);
    word(nfa, names, "pragma", after_pragma);
    size_t compilers = then(nfa, after_pragma);
    size_t after_compiler = space(nfa);
    word(nfa, compilers, "GCC", after_compiler);
    word(nfa, compilers, "clang", after_compiler);
    word(nfa, then(nfa, after_compiler), "dependency", header);
}

static void directives(struct clex_nfa *nfa)
{
    nfa->line_start = space(nfa);
    size_t after_hash = space(nfa);
    size_t percent = fresh(nfa);
    move_char(nfa, nfa->line_start, '#', after_hash);
    move_char(nfa, nfa->line_start, '%', percent);
    move_char(nfa, percent, ':', after_hash);
    size_t names = then(nfa, after_hash);
    nfa->raw_end = fresh(nfa);
    word(nfa, names, "error", nfa->raw_end);
    word(nfa, names, "warning", nfa->raw_end);
    nfa->directive_end = space(nfa);
    static const char *const included[] = {"include", "include_next", "import", "embed", "__include_macros"};
    for (size_t i = 0; i < 5; i++) {
        word(nfa, names, included[i], nfa->directive_end);
    }
    pragma(nfa, names, nfa->directive_end);
}

static void has(struct clex_nfa *nfa)
{
    nfa->word_start = fresh(nfa);
    size_t kinds = fresh(nfa);
    word(nfa, nfa->word_start, "__has_", kinds);
    size_t after_kind = space(nfa);
    static const char *const included[] = {"include", "include_next", "embed"};
    for (size_t i = 0; i < 3; i++) {
        word(nfa, kinds, included[i], after_kind);
    }
    size_t open = then(nfa, after_kind);
    nfa->has_end = space(nfa);
    move_char(nfa, open, '(', nfa->has_end);
}

void clex_build(struct arena *arena, struct clex_nfa *nfa)
{
    nfa->states = arena_allocate(arena, CLEX_STATES * sizeof *nfa->states);
    nfa->count = 0;
    directives(nfa);
    has(nfa);
}

static void add(struct clex_set *set, size_t state)
{
    set->bits[state / 64] |= (uint64_t)1 << (state % 64);
}

bool clex_has(const struct clex_set *set, size_t state)
{
    return (set->bits[state / 64] >> (state % 64) & 1u) != 0;
}

static void close_over(const struct clex_nfa *nfa, struct clex_set *set)
{
    for (size_t i = 0; i < nfa->count; i++) {
        if (nfa->states[i].epsilon != no_state && clex_has(set, i)) {
            add(set, nfa->states[i].epsilon);
        }
    }
}

struct clex_set clex_start(const struct clex_nfa *nfa)
{
    struct clex_set set;
    memset(&set, 0, sizeof set);
    add(&set, nfa->line_start);
    add(&set, nfa->word_start);
    close_over(nfa, &set);
    return set;
}

static bool passes(const struct clex_move *how, uint32_t point)
{
    switch (how->test) {
    case CLEX_TEST_CHAR:
        return point == how->wanted;
    case CLEX_TEST_BLANK:
        return clex_is_blank(point);
    case CLEX_TEST_HEX:
        return clex_is_hex(point);
    default:
        return point != '}' && point != '\n';
    }
}

static void advance(const struct clex_nfa *nfa, size_t state, uint32_t point, struct clex_set *next)
{
    const struct clex_state *from = &nfa->states[state];
    for (size_t i = 0; i < from->move_count; i++) {
        if (passes(&from->moves[i], point)) {
            add(next, from->moves[i].target);
        }
    }
}

void clex_step(const struct clex_nfa *nfa, struct clex_set *set, uint32_t point)
{
    struct clex_set next;
    memset(&next, 0, sizeof next);
    for (size_t i = 0; i < CLEX_WORDS; i++) {
        uint64_t bits = set->bits[i];
        while (bits != 0) {
            size_t low = (size_t)__builtin_ctzll(bits);
            advance(nfa, i * 64 + low, point, &next);
            bits &= bits - 1;
        }
    }
    close_over(nfa, &next);
    if (!clex_is_word(point)) {
        add(&next, nfa->word_start);
    }
    *set = next;
}
