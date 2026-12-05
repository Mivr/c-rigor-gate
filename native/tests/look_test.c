#include "look.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

static int failed = 0;

static void check(const char *name, bool is_right)
{
    failed += !is_right;
    printf("%s - %s\n", is_right ? "ok" : "not ok", name);
}

static bool is_blamed(struct arena *arena, const char *path)
{
    struct failure failure;
    failure_clear(&failure);
    if (look_all_worked(arena, &failure)) {
        return false;
    }
    char message[200];
    snprintf(message, sizeof message, "%.*s", (int)failure.message.length, failure.message.bytes);
    return strstr(message, path) != NULL;
}

static void check_absent(void)
{
    static const int others[] = {EACCES, EPERM, ELOOP, EIO, ENOMEM, EMFILE, ENFILE, ENAMETOOLONG, EINTR, ESTALE, EOVERFLOW};
    check("no file and no directory on the way", look_means_absent(ENOENT) && look_means_absent(ENOTDIR));
    bool is_any = false;
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) {
        is_any = is_any || look_means_absent(others[i]);
    }
    check("nothing else counts as absent", !is_any);
}

int main(void)
{
    struct arena arena;
    struct failure failure;
    struct stat status;
    arena_open(&arena);
    failure_clear(&failure);
    check_absent();
    check("a directory", look_at("/", &status) && S_ISDIR(status.st_mode) && look_behind("/proc/self", &status) && S_ISDIR(status.st_mode));
    check("a file that is not there", !look_at("/proc/self/none", &status) && !look_behind("/proc/version/none", &status));
    check("is no failure", look_all_worked(&arena, &failure) && !failure.raised);
    look_note("the first", EIO);
    look_note("the second", EACCES);
    check("the first failure stays", is_blamed(&arena, "the first") && is_blamed(&arena, "the first"));
    arena_close(&arena);
    return failed != 0;
}
