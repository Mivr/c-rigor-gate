#define _POSIX_C_SOURCE 200809L

#include "arena.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <linux/mman.h>

#include <sanitizer/asan_interface.h>

enum { ARENA_BLOCK_SIZE = 1 << 20, FENCED_BLOCK_SIZE = 1 << 24, ARENA_ALIGNMENT = 16, OUT_OF_MEMORY_EXIT = 2 };

struct arena_block {
    struct arena_block *previous;
    size_t used;
    size_t capacity;
    _Alignas(ARENA_ALIGNMENT) unsigned char bytes[];
};

static size_t fenced_bytes = 0;
static size_t fenced_blocks = 0;

size_t arena_fenced_bytes(void)
{
    return fenced_bytes;
}

size_t arena_fenced_blocks(void)
{
    return fenced_blocks;
}

static _Noreturn void out_of_memory(void)
{
    fputs("rigor: internal error: MemoryError: out of memory\n", stderr);
    exit(OUT_OF_MEMORY_EXIT);
}

void arena_open(struct arena *arena)
{
    arena->newest = NULL;
    arena->fenced = false;
}

void arena_open_fenced(struct arena *arena)
{
    arena->newest = NULL;
    arena->fenced = true;
}

static void fence(struct arena_block *block)
{
    size_t length = sizeof *block + block->capacity;
    if (mmap(block, length, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) {
        out_of_memory();
    }
    fenced_bytes -= length;
}

static void release_newest(struct arena *arena)
{
    struct arena_block *previous = arena->newest->previous;
    if (arena->fenced) {
        fence(arena->newest);
    } else {
        free(arena->newest);
    }
    arena->newest = previous;
}

void arena_close(struct arena *arena)
{
    while (arena->newest != NULL) {
        release_newest(arena);
    }
}

void arena_clear(struct arena *arena)
{
    while (arena->newest != NULL && arena->newest->previous != NULL) {
        release_newest(arena);
    }
    if (arena->newest != NULL) {
        ASAN_POISON_MEMORY_REGION(arena->newest->bytes, arena->newest->used);
        arena->newest->used = 0;
    }
}

static struct arena_block *new_block(const struct arena *arena, size_t capacity)
{
    size_t length = sizeof(struct arena_block) + capacity;
    if (!arena->fenced) {
        return malloc(length);
    }
    void *mapped = mmap(NULL, length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped == MAP_FAILED) {
        return NULL;
    }
    fenced_bytes += length;
    fenced_blocks++;
    return mapped;
}

static struct arena_block *add_block(struct arena *arena, size_t size)
{
    size_t least = arena->fenced ? FENCED_BLOCK_SIZE : ARENA_BLOCK_SIZE;
    size_t capacity = size > least ? 2 * size : least;
    struct arena_block *block = new_block(arena, capacity);
    if (block == NULL) {
        out_of_memory();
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
