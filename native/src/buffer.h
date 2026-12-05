#ifndef RIGOR_BUFFER_H
#define RIGOR_BUFFER_H

#include "arena.h"
#include "text.h"

struct buffer {
    struct arena *arena;
    char *bytes;
    size_t length;
    size_t capacity;
};

void buffer_start(struct buffer *buffer, struct arena *arena);
void buffer_add(struct buffer *buffer, const char *bytes, size_t length);
void buffer_add_text(struct buffer *buffer, struct text value);
void buffer_add_string(struct buffer *buffer, const char *zero_terminated);
void buffer_add_byte(struct buffer *buffer, char byte);
void buffer_add_padded(struct buffer *buffer, struct text value, size_t width);
void buffer_add_unsigned(struct buffer *buffer, unsigned long long number);
void buffer_add_signed(struct buffer *buffer, long long number);
void buffer_add_hex(struct buffer *buffer, unsigned long number, int digits);
void buffer_add_code_point(struct buffer *buffer, unsigned long code_point);
char *buffer_reserve(struct buffer *buffer, size_t extra);
void buffer_commit(struct buffer *buffer, size_t count);
void buffer_trim(struct buffer *buffer);
struct text buffer_text(const struct buffer *buffer);
struct text buffer_wrapped(struct arena *arena, const char *before, struct text middle, const char *after);

#endif
