#ifndef RIGOR_SCAN_LINE_STATE_H
#define RIGOR_SCAN_LINE_STATE_H

#include <stdbool.h>
#include <stddef.h>

enum { LINE_THREAD_CAPACITY = 64 };

struct line_thread {
    unsigned char pattern;
    unsigned char offset;
    unsigned char blank;
};

struct line_state {
    struct line_thread threads[LINE_THREAD_CAPACITY];
    size_t thread_count;
    bool starts_word;
};

void line_state_start(struct line_state *state);
void line_state_read(struct line_state *state, unsigned long code_point);
bool line_state_is_raw(const struct line_state *state);
bool line_state_takes_header_name(const struct line_state *state);
bool is_directive_blank(unsigned long code_point);

#endif
