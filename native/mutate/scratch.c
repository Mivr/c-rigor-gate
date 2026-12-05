#define _POSIX_C_SOURCE 200809L

#include "scratch.h"

#include "file_io.h"
#include "paths.h"
#include "tree_remove.h"

#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static const char name_pattern[] = "mutant-XXXXXX";

static bool is_usable(const char *directory)
{
    struct stat status;
    return directory != NULL && *directory != '\0' && stat(directory, &status) == 0 && S_ISDIR(status.st_mode) &&
           access(directory, W_OK | X_OK) == 0;
}

static const char *scratch_root(void)
{
    const char *const candidates[] = {getenv("TMPDIR"), getenv("TEMP"), getenv("TMP"), "/tmp", "/var/tmp", "/usr/tmp"};
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0]; i++) {
        if (is_usable(candidates[i])) {
            return candidates[i];
        }
    }
    return ".";
}

const char *scratch_path(struct arena *arena, struct text directory, const char *name)
{
    struct text path = path_join(arena, directory, text_of(name));
    return arena_copy(arena, path.bytes, path.length);
}

bool scratch_open(struct work work, struct text *directory)
{
    struct text base;
    if (!file_current_directory(work.arena, &base, work.failure)) {
        return false;
    }
    struct text root = path_absolute(work.arena, base, text_of(scratch_root()));
    struct text pattern = path_join(work.arena, root, text_of(name_pattern));
    char *made = arena_copy(work.arena, pattern.bytes, pattern.length);
    if (mkdtemp(made) == NULL) {
        return file_os_error(work.arena, errno, arena_copy(work.arena, root.bytes, root.length), work.failure);
    }
    *directory = text_of(made);
    return true;
}

bool scratch_close(struct work work, struct text directory)
{
    return tree_remove(work.arena, arena_copy(work.arena, directory.bytes, directory.length), work.failure);
}
