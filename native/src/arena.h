#ifndef RIGOR_ARENA_H
#define RIGOR_ARENA_H

#include <stdbool.h>
#include <stddef.h>

struct arena_block;

struct arena {
    struct arena_block *newest;
    bool fenced;
};

void arena_open(struct arena *arena);
void arena_open_fenced(struct arena *arena);
size_t arena_fenced_bytes(void);
size_t arena_fenced_blocks(void);
void arena_close(struct arena *arena);
void arena_clear(struct arena *arena);
void *arena_allocate(struct arena *arena, size_t size);
bool arena_resize(struct arena *arena, const void *start, size_t size, size_t wanted);
char *arena_copy(struct arena *arena, const char *bytes, size_t length);

#endif
