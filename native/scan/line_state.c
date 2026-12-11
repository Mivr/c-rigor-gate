#include "line_state.h"

#include "identifier_chars.h"
#include "unicode_normal.h"

enum blank_state {
    BLANK_READY = 0,
    BLANK_SHORT_REST = 3,
    BLANK_LONG = 8,
    BLANK_BACKSLASH = 9,
    BLANK_AFTER_U = 10,
    BLANK_OPENS = 11,
    BLANK_BRACED = 12,
    BLANK_BROKEN = 13
};

enum { RAW_PATTERN_COUNT = 4, FIRST_WORD_PATTERN = 18, OPENING_BRACE = 0x7B, CLOSING_BRACE = 0x7D };

static const char *const patterns[] = {
    " # error",
    " # warning",
    " %: error",
    " %: warning",
    " # include ",
    " # include_next ",
    " # import ",
    " # embed ",
    " # __include_macros ",
    " # pragma GCC dependency ",
    " # pragma clang dependency ",
    " %: include ",
    " %: include_next ",
    " %: import ",
    " %: embed ",
    " %: __include_macros ",
    " %: pragma GCC dependency ",
    " %: pragma clang dependency ",
    "__has_include ( ",
    "__has_include_next ( ",
    "__has_embed ( ",
};

enum { PATTERN_COUNT = sizeof patterns / sizeof patterns[0] };

bool is_directive_blank(unsigned long code_point)
{
    return code_point == 0 || code_point == 0x180E || (code_point != '\n' && unicode_is_space(code_point));
}

static bool is_hex_digit(unsigned long code_point)
{
    unsigned long lower = code_point | 0x20;
    return (code_point >= '0' && code_point <= '9') || (code_point < 0x80 && lower >= 'a' && lower <= 'f');
}

static enum blank_state after_backslash(unsigned long code_point)
{
    if (code_point == 'u') {
        return BLANK_AFTER_U;
    }
    return code_point == 'U' ? BLANK_LONG : code_point == 'N' ? BLANK_OPENS : BLANK_BROKEN;
}

static enum blank_state next_blank(enum blank_state state, unsigned long code_point)
{
    if (state == BLANK_BACKSLASH) {
        return after_backslash(code_point);
    }
    if (state == BLANK_BRACED) {
        return code_point == CLOSING_BRACE ? BLANK_READY : BLANK_BRACED;
    }
    if (code_point == OPENING_BRACE && (state == BLANK_AFTER_U || state == BLANK_OPENS)) {
        return BLANK_BRACED;
    }
    if (state == BLANK_OPENS || !is_hex_digit(code_point)) {
        return BLANK_BROKEN;
    }
    return state == BLANK_AFTER_U ? BLANK_SHORT_REST : (enum blank_state)(state - 1);
}

static bool advance(struct line_thread *thread, unsigned long code_point)
{
    const char *pattern = patterns[thread->pattern];
    if (pattern[thread->offset] == ' ') {
        if (thread->blank != BLANK_READY) {
            thread->blank = (unsigned char)next_blank((enum blank_state)thread->blank, code_point);
            return thread->blank != BLANK_BROKEN;
        }
        if (code_point == '\\' || is_directive_blank(code_point)) {
            thread->blank = code_point == '\\' ? BLANK_BACKSLASH : BLANK_READY;
            return true;
        }
        thread->offset++;
    }
    bool matches = pattern[thread->offset] != '\0' && (unsigned long)(unsigned char)pattern[thread->offset] == code_point;
    thread->offset++;
    return matches;
}

static void keep(struct line_state *state, struct line_thread thread)
{
    for (size_t i = 0; i < state->thread_count; i++) {
        const struct line_thread *known = &state->threads[i];
        if (known->pattern == thread.pattern && known->offset == thread.offset && known->blank == thread.blank) {
            return;
        }
    }
    if (state->thread_count < LINE_THREAD_CAPACITY) {
        state->threads[state->thread_count++] = thread;
    }
}

void line_state_start(struct line_state *state)
{
    state->thread_count = 0;
    state->starts_word = true;
    for (size_t i = 0; i < FIRST_WORD_PATTERN; i++) {
        struct line_thread thread = {(unsigned char)i, 0, BLANK_READY};
        state->threads[state->thread_count++] = thread;
    }
}

static void start_words(struct line_state *state)
{
    for (size_t i = FIRST_WORD_PATTERN; i < PATTERN_COUNT; i++) {
        struct line_thread thread = {(unsigned char)i, 1, BLANK_READY};
        keep(state, thread);
    }
}

void line_state_read(struct line_state *state, unsigned long code_point)
{
    size_t count = state->thread_count;
    state->thread_count = 0;
    for (size_t i = 0; i < count; i++) {
        struct line_thread thread = state->threads[i];
        if (advance(&thread, code_point)) {
            keep(state, thread);
        }
    }
    if (code_point == '_' && state->starts_word) {
        start_words(state);
    }
    state->starts_word = !identifier_continues(code_point);
}

static bool is_complete(const struct line_thread *thread)
{
    const char *rest = patterns[thread->pattern] + thread->offset;
    return rest[0] == '\0' || (rest[0] == ' ' && rest[1] == '\0' && thread->blank == BLANK_READY);
}

bool line_state_is_raw(const struct line_state *state)
{
    for (size_t i = 0; i < state->thread_count; i++) {
        if (state->threads[i].pattern < RAW_PATTERN_COUNT && is_complete(&state->threads[i])) {
            return true;
        }
    }
    return false;
}

bool line_state_takes_header_name(const struct line_state *state)
{
    for (size_t i = 0; i < state->thread_count; i++) {
        if (state->threads[i].pattern >= RAW_PATTERN_COUNT && is_complete(&state->threads[i])) {
            return true;
        }
    }
    return false;
}
