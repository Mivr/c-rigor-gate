#define _POSIX_C_SOURCE 200809L

#include "look.h"

#include "file_io.h"

#include <errno.h>
#include <stdio.h>

enum { PATH_CAPACITY = 4096 };

static int first_problem = 0;
static char first_path[PATH_CAPACITY] = "";

bool look_means_absent(int error_number)
{
    return error_number == ENOENT || error_number == ENOTDIR;
}

void look_note(const char *path, int error_number)
{
    if (first_problem == 0 && !look_means_absent(error_number)) {
        first_problem = error_number;
        snprintf(first_path, sizeof first_path, "%s", path);
    }
}

static bool note_result(const char *path, int result)
{
    if (result != 0) {
        look_note(path, errno);
    }
    return result == 0;
}

bool look_at(const char *path, struct stat *status)
{
    return note_result(path, lstat(path, status));
}

bool look_behind(const char *path, struct stat *status)
{
    return note_result(path, stat(path, status));
}

bool look_all_worked(struct arena *arena, struct failure *failure)
{
    return first_problem == 0 || file_os_error(arena, first_problem, first_path, failure);
}
