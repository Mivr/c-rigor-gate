#include "arena.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sanitizer/asan_interface.h>

enum { ARENA_BLOCK_SIZE = 1 << 20, ARENA_ALIGNMENT = 16, OUT_OF_MEMORY_EXIT = 2 };

struct arena_block {
    struct arena_block *previous;
    size_t used;
    size_t capacity;
    _Alignas(ARENA_ALIGNMENT) unsigned char bytes[];
};

void arena_open(struct arena *arena)
{
    arena->newest = NULL;
}

void arena_close(struct arena *arena)
{
    while (arena->newest != NULL) {
        struct arena_block *previous = arena->newest->previous;
        free(arena->newest);
        arena->newest = previous;
    }
}

void arena_clear(struct arena *arena)
{
    while (arena->newest != NULL && arena->newest->previous != NULL) {
        struct arena_block *previous = arena->newest->previous;
        free(arena->newest);
        arena->newest = previous;
    }
    if (arena->newest != NULL) {
        ASAN_POISON_MEMORY_REGION(arena->newest->bytes, arena->newest->used);
        arena->newest->used = 0;
    }
}

static struct arena_block *add_block(struct arena *arena, size_t size)
{
    size_t capacity = size > ARENA_BLOCK_SIZE ? 2 * size : ARENA_BLOCK_SIZE;
    struct arena_block *block = malloc(sizeof *block + capacity);
    if (block == NULL) {
        fputs("rigor: internal error: MemoryError: out of memory\n", stderr);
        exit(OUT_OF_MEMORY_EXIT);
    }
    block->previous = arena->newest;
    block->used = 0;
    block->capacity = capacity;
    arena->newest = block;
    return block;
}

static size_t round_up(size_t size)
{
    return (size + ARENA_ALIGNMENT - 1) / ARENA_ALIGNMENT * ARENA_ALIGNMENT;
}

void *arena_allocate(struct arena *arena, size_t size)
{
    size_t rounded = round_up(size);
    struct arena_block *block = arena->newest;
    if (block == NULL || block->capacity - block->used < rounded) {
        block = add_block(arena, rounded);
    }
    void *start = block->bytes + block->used;
    block->used += rounded;
    ASAN_UNPOISON_MEMORY_REGION(start, rounded);
    return start;
}

bool arena_resize(struct arena *arena, const void *start, size_t size, size_t wanted)
{
    struct arena_block *block = arena->newest;
    size_t rounded = round_up(size);
    if (block == NULL || block->used < rounded || (const unsigned char *)start != block->bytes + (block->used - rounded)) {
        return false;
    }
    size_t before = block->used - rounded;
    if (block->capacity - before < round_up(wanted)) {
        return false;
    }
    block->used = before + round_up(wanted);
    ASAN_UNPOISON_MEMORY_REGION(block->bytes + before, round_up(wanted));
    return true;
}

char *arena_copy(struct arena *arena, const char *bytes, size_t length)
{
    char *copy = arena_allocate(arena, length + 1);
    if (length > 0) {
        memcpy(copy, bytes, length);
    }
    copy[length] = '\0';
    return copy;
}
