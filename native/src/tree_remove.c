#define _POSIX_C_SOURCE 200809L

#include "tree_remove.h"

#include "file_io.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int remove_tree(int parent, const char *name);

static int remove_entries(DIR *stream)
{
    int problem = 0;
    for (const struct dirent *entry = readdir(stream); entry != NULL && problem == 0; entry = readdir(stream)) {
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
            problem = remove_tree(dirfd(stream), entry->d_name);
        }
    }
    return problem;
}

static int unless_missing(int problem)
{
    return problem == ENOENT ? 0 : problem;
}

static int remove_directory(int parent, const char *name)
{
    int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    int descriptor = openat(parent, name, flags);
    if (descriptor < 0 && errno == EACCES && fchmodat(parent, name, S_IRWXU, 0) == 0) {
        descriptor = openat(parent, name, flags);
    }
    DIR *stream = descriptor < 0 ? NULL : fdopendir(descriptor);
    if (stream == NULL) {
        return unless_missing(errno);
    }
    fchmod(descriptor, S_IRWXU);
    int problem = remove_entries(stream);
    closedir(stream);
    return problem != 0 || unlinkat(parent, name, AT_REMOVEDIR) == 0 ? problem : unless_missing(errno);
}

static int remove_tree(int parent, const char *name)
{
    if (unlinkat(parent, name, 0) == 0) {
        return 0;
    }
    return errno == ENOENT ? 0 : remove_directory(parent, name);
}

bool tree_remove(struct arena *arena, const char *path, struct failure *failure)
{
    int problem = remove_tree(AT_FDCWD, path);
    return problem == 0 || file_os_error(arena, problem, path, failure);
}
