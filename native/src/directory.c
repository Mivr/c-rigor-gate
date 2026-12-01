#define _POSIX_C_SOURCE 200809L

#include "directory.h"

#include "buffer.h"
#include "file_io.h"
#include "look.h"

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

bool directory_exists(const char *path)
{
    struct stat status;
    return look_behind(path, &status) && S_ISDIR(status.st_mode);
}

bool path_is_link(const char *path)
{
    struct stat status;
    return look_at(path, &status) && S_ISLNK(status.st_mode);
}

bool path_lexists(const char *path)
{
    struct stat status;
    return look_at(path, &status);
}

static bool is_dot_entry(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

static struct dirent *next_entry(DIR *stream)
{
    errno = 0;
    return readdir(stream);
}

static int collect_names(struct arena *arena, DIR *stream, struct buffer *names)
{
    for (struct dirent *entry = next_entry(stream); entry != NULL; entry = next_entry(stream)) {
        if (!is_dot_entry(entry->d_name)) {
            struct text name = text_of(arena_copy(arena, entry->d_name, strlen(entry->d_name)));
            buffer_add(names, (const char *)&name, sizeof name);
        }
    }
    return errno;
}

bool directory_list(struct arena *arena, const char *path, struct directory_listing *listing, struct failure *failure)
{
    DIR *stream = opendir(path);
    if (stream == NULL) {
        return file_os_error(arena, errno, path, failure);
    }
    struct buffer names;
    buffer_start(&names, arena);
    int problem = collect_names(arena, stream, &names);
    closedir(stream);
    if (problem != 0) {
        return file_os_error(arena, problem, path, failure);
    }
    listing->count = names.length / sizeof *listing->names;
    listing->names = arena_allocate(arena, (listing->count + 1) * sizeof *listing->names);
    if (listing->count > 0) {
        memcpy(listing->names, names.bytes, listing->count * sizeof *listing->names);
    }
    text_sort(listing->names, listing->count);
    return true;
}

char *directory_join(struct arena *arena, const char *directory, struct text name)
{
    struct buffer path;
    buffer_start(&path, arena);
    buffer_add_string(&path, directory);
    size_t length = strlen(directory);
    if (length > 0 && directory[length - 1] != '/') {
        buffer_add_byte(&path, '/');
    }
    buffer_add_text(&path, name);
    buffer_add(&path, "", 0);
    return path.bytes;
}

char *path_parent(struct arena *arena, const char *path)
{
    const char *slash = strrchr(path, '/');
    if (slash == NULL) {
        return arena_copy(arena, "", 0);
    }
    size_t end = (size_t)(slash - path) + 1;
    while (end > 1 && path[end - 1] == '/') {
        end--;
    }
    return arena_copy(arena, path, end);
}
