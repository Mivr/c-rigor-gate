#ifndef RIGOR_MUTATE_SOURCE_H
#define RIGOR_MUTATE_SOURCE_H

#include "work.h"

struct span {
    bool known;
    size_t begin;
    size_t end;
};

struct source {
    struct text data;
    struct list newlines;
};

void source_open(struct arena *arena, struct text data, struct source *source);
size_t source_line_at(const struct source *source, size_t offset);
struct text source_slice(const struct source *source, struct span span);
bool source_has(const struct source *source, size_t offset, struct text token);
size_t source_skip_blank(const struct source *source, size_t offset, size_t stop);
struct span source_token_between(const struct source *source, size_t start, size_t stop, struct text token);
struct text source_identifier(const struct source *source, size_t offset);

#endif
