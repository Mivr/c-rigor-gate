#include "arena.h"

#include <stdio.h>
#include <string.h>

enum { SMALL = 100, LARGE = 3 << 20, MANY = 40000 };

static int failed = 0;

static void check(const char *name, bool is_right)
{
    failed += !is_right;
    printf("%s - %s\n", is_right ? "ok" : "not ok", name);
}

static bool is_reused(void)
{
    struct arena arena;
    arena_open(&arena);
    char *first = arena_allocate(&arena, SMALL);
    arena_allocate(&arena, LARGE);
    arena_allocate(&arena, SMALL);
    arena_clear(&arena);
    char *again = arena_allocate(&arena, SMALL);
    arena_close(&arena);
    return again == first;
}

static bool is_whole_after_clear(void)
{
    struct arena arena;
    arena_open(&arena);
    bool is_whole = true;
    for (size_t i = 0; i < MANY && is_whole; i++) {
        char *bytes = arena_allocate(&arena, SMALL);
        memset(bytes, (int)(i % SMALL), SMALL);
        is_whole = arena_resize(&arena, bytes, SMALL, 2 * SMALL) && bytes[SMALL - 1] == (char)(i % SMALL);
        memset(bytes + SMALL, 1, SMALL);
        arena_clear(&arena);
    }
    arena_close(&arena);
    return is_whole;
}

static bool is_empty_cleared(void)
{
    struct arena arena;
    arena_open(&arena);
    arena_clear(&arena);
    char *bytes = arena_allocate(&arena, SMALL);
    memset(bytes, 1, SMALL);
    arena_close(&arena);
    return bytes != NULL;
}

static int read_after_clear(void)
{
    struct arena arena;
    arena_open(&arena);
    volatile char *bytes = arena_allocate(&arena, SMALL);
    bytes[0] = 1;
    arena_clear(&arena);
    char seen = bytes[0];
    arena_close(&arena);
    printf("a read after arena_clear was not stopped: %d\n", seen);
    return 1;
}

int main(int argument_count, char **arguments)
{
    if (argument_count > 1 && strcmp(arguments[1], "--read-after-clear") == 0) {
        return read_after_clear();
    }
    check("a cleared arena gives its oldest block again", is_reused());
    check("a block cleared many times is whole each time, and grows in place", is_whole_after_clear());
    check("an empty arena can be cleared", is_empty_cleared());
    return failed != 0;
}
