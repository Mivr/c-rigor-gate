#define _POSIX_C_SOURCE 200809L

#include "tree_files.h"

#include "directory.h"
#include "files.h"
#include "repo_path.h"
#include "sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

enum { PLAIN_MODE = 0644, EXECUTABLE_MODE = 0755 };

bool tree_place(const struct grading *grading, const char *root, struct text path, const char **place)
{
    if (repo_path_unsafe_reason(path) != NULL) {
        return grading_refuse(grading, "refusing to write ", path);
    }
    *place = directory_join(grading->arena, root, path);
    const char *parent = path_parent(grading->arena, *place);
    return directory_exists(parent) || files_make_directories(grading->arena, parent, true, grading->failure);
}

static bool write_new(const struct grading *grading, const char *place, const struct tree_file *file)
{
    int descriptor = open(place, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, PLAIN_MODE);
    if (descriptor < 0) {
        return file_os_error(grading->arena, errno, place, grading->failure);
    }
    bool written = file_write_all(descriptor, file->data) && fchmod(descriptor, file->executable ? EXECUTABLE_MODE : PLAIN_MODE) == 0;
    int problem = errno;
    if (close(descriptor) != 0 && written) {
        problem = errno;
        written = false;
    }
    return written || file_os_error(grading->arena, problem, place, grading->failure);
}

static void note(const struct tree_writer *writer, struct text path, struct text data)
{
    struct arena *arena = writer->grading->arena;
    json_put(arena, writer->manifest, path, json_string(arena, sha256_text(arena, data)));
}

bool tree_write(const struct tree_writer *writer, const struct tree_file *file)
{
    const char *place = NULL;
    if (!tree_place(writer->grading, writer->root, file->path, &place) || !write_new(writer->grading, place, file)) {
        return false;
    }
    note(writer, file->path, file->data);
    return true;
}

bool tree_write_link(const struct tree_writer *writer, struct text path, struct text target)
{
    const struct grading *grading = writer->grading;
    const char *place = NULL;
    if (!tree_place(grading, writer->root, path, &place)) {
        return false;
    }
    if (symlink(arena_copy(grading->arena, target.bytes, target.length), place) != 0) {
        return file_os_error(grading->arena, errno, place, grading->failure);
    }
    note(writer, path, target);
    return true;
}
