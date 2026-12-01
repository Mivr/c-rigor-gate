#ifndef RIGOR_TOML_READER_H
#define RIGOR_TOML_READER_H

#include "buffer.h"
#include "failure.h"
#include "json.h"

enum { TOML_END = -1 };

enum toml_frames { TOML_STRING_FRAMES = 2, TOML_COMMENT_FRAMES = 2 };

struct toml_reader {
    struct arena *arena;
    struct text source;
    size_t offset;
    struct failure *failure;
    size_t python_frames;
};

struct toml_key {
    struct text *parts;
    size_t count;
};

bool toml_error(struct toml_reader *reader, size_t offset, struct text message);
bool toml_error_literal(struct toml_reader *reader, size_t offset, const char *message);
bool toml_unsupported(struct toml_reader *reader, const char *what);
bool toml_frames_fit(struct toml_reader *reader, size_t needed);
int toml_peek(const struct toml_reader *reader, size_t ahead);
bool toml_starts_with(const struct toml_reader *reader, const char *literal);
void toml_skip_spaces(struct toml_reader *reader);
bool toml_skip_until(struct toml_reader *reader, const char *expected, bool newline_allowed, bool error_at_end);
bool toml_skip_comment(struct toml_reader *reader);
bool toml_skip_array_space(struct toml_reader *reader);
bool toml_is_control(int character, bool newline_allowed);
void toml_add_key_repr(struct buffer *out, struct toml_key key);

#endif
