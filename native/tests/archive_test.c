#define _POSIX_C_SOURCE 200809L

#include "archive.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { SIZE_AT = 124, SIZE_FIELD = 12, BLOCK = 512, PATH_LENGTH = 4096 };

static const unsigned long long largest = 077777777777ULL;

static int failed = 0;

static void check(const char *name, bool is_right)
{
    failed += !is_right;
    printf("%s - %s\n", is_right ? "ok" : "not ok", name);
}

static void check_size_field(struct arena *arena)
{
    struct archive archive;
    struct failure failure = {false, NULL, {NULL, 0}};
    archive_start(&archive, arena);
    bool added = archive_add_file(&archive, text_of("a"), text_of("hello"), &failure);
    struct text bytes = archive_finish(&archive);
    check("a small file is added", added && !failure.raised);
    check("its size in the header", bytes.length == 4 * BLOCK && memcmp(bytes.bytes + SIZE_AT, "00000000005", SIZE_FIELD) == 0);
}

static void check_too_large(struct arena *arena)
{
    struct archive archive;
    struct failure failure = {false, NULL, {NULL, 0}};
    archive_start(&archive, arena);
    bool added = archive_add_file(&archive, text_of("big/file"), (struct text){NULL, (size_t)largest + 1}, &failure);
    check("a file of 8 GiB is refused", !added && failure.raised && strcmp(failure.kind, "InternalError") == 0);
    check("the refusal names the file", text_is(failure.message, "a file of 8 GiB or more does not fit a tar header: big/file"));
    check("nothing of it is in the archive", archive_finish(&archive).length == 2 * BLOCK);
}

static void check_sparse_file(struct arena *arena)
{
    const char *scratch = getenv("TMPDIR") == NULL ? "/tmp" : getenv("TMPDIR");
    char *directory = arena_allocate(arena, PATH_LENGTH);
    char *file = arena_allocate(arena, PATH_LENGTH);
    snprintf(directory, PATH_LENGTH, "%s/archive_test.XXXXXX", scratch);
    const char *made = mkdtemp(directory);
    struct archive archive;
    struct failure failure = {false, NULL, {NULL, 0}};
    snprintf(file, PATH_LENGTH, "%s/big", directory);
    int descriptor = made == NULL ? -1 : open(file, O_CREAT | O_WRONLY, 0600);
    bool sparse = descriptor >= 0 && ftruncate(descriptor, (off_t)largest + 1) == 0;
    archive_start(&archive, arena);
    check("a sparse file of 8 GiB is made", sparse);
    check("a tree with it is refused before the file is read", sparse && !archive_add_tree(&archive, directory, &failure) &&
                                                                      text_is(failure.message, "a file of 8 GiB or more does not fit a tar header: big"));
    if (descriptor >= 0) {
        close(descriptor);
    }
    unlink(file);
    rmdir(directory);
}

int main(void)
{
    struct arena arena;
    arena_open(&arena);
    check("the largest size fits", archive_fits((size_t)largest));
    check("one byte more does not", !archive_fits((size_t)largest + 1));
    check_size_field(&arena);
    check_too_large(&arena);
    check_sparse_file(&arena);
    arena_close(&arena);
    return failed != 0;
}
