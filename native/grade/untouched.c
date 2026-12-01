#define _POSIX_C_SOURCE 200809L

#include "untouched.h"

#include "directory.h"
#include "file_io.h"
#include "layout_text.h"
#include "sha256.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>

struct file_stamp {
    ino_t inode;
    struct timespec changed;
};

struct untouched_files {
    const char *root;
    struct text_set paths;
    struct text *hashes;
    struct file_stamp *stamps;
    size_t found;
};

static bool read_stamp(const char *path, struct file_stamp *stamp)
{
    struct stat status;
    bool is_file = lstat(path, &status) == 0 && S_ISREG(status.st_mode);
    *stamp = (struct file_stamp){is_file ? status.st_ino : 0, is_file ? status.st_ctim : (struct timespec){0, 0}};
    return is_file;
}

static struct text_set paths_on_disk(struct arena *arena, const struct json_value *manifest)
{
    struct text *paths = arena_allocate(arena, (manifest->count + 1) * sizeof *paths);
    struct text_set set;
    size_t count = 0;
    for (size_t i = 0; i < manifest->count; i++) {
        struct text path = manifest->members[i].key;
        paths[count] = path;
        count += memchr(path.bytes, '\\', path.length) == NULL ? 1 : 0;
    }
    text_set_build(arena, paths, count, &set);
    return set;
}

bool untouched_record(const struct grading *grading, const struct assembled_tree *tree, struct untouched_files **files)
{
    struct arena *arena = grading->arena;
    struct untouched_files *made = arena_allocate(arena, sizeof *made);
    made->root = directory_join(arena, grading_path(grading, tree->name), grading->options.cell);
    made->paths = paths_on_disk(arena, tree->product);
    made->hashes = arena_allocate(arena, (made->paths.count + 1) * sizeof *made->hashes);
    made->stamps = arena_allocate(arena, (made->paths.count + 1) * sizeof *made->stamps);
    for (size_t i = 0; i < made->paths.count; i++) {
        const char *path = directory_join(arena, made->root, made->paths.items[i]);
        made->hashes[i] = json_get(tree->product, made->paths.items[i])->string;
        if (!read_stamp(path, &made->stamps[i])) {
            return file_os_error(arena, errno, path, grading->failure);
        }
    }
    *files = made;
    return true;
}

static bool refuse(const struct grading *grading, const struct untouched_files *files, struct text path)
{
    struct buffer message;
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, "the grade wrote into the product's directory ");
    buffer_add_string(&message, files->root);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, path);
    return failure_raise(grading->failure, "InternalError", buffer_text(&message));
}

static bool is_untouched(struct arena *scratch, const struct untouched_files *files, size_t index)
{
    const char *path = directory_join(scratch, files->root, files->paths.items[index]);
    const struct file_stamp *before = &files->stamps[index];
    struct file_stamp after;
    struct text data;
    struct failure ignored;
    failure_clear(&ignored);
    return read_stamp(path, &after) && after.inode == before->inode && after.changed.tv_sec == before->changed.tv_sec &&
           after.changed.tv_nsec == before->changed.tv_nsec && file_read(scratch, path, &data, &ignored) &&
           text_equal(sha256_text(scratch, data), files->hashes[index]);
}

static bool has_below(const struct untouched_files *files, struct text directory)
{
    bool found = false;
    for (size_t i = 0; !found && i < files->paths.count; i++) {
        struct text path = files->paths.items[i];
        found = path.length > directory.length && path.bytes[directory.length] == '/' && text_starts_with(path, directory);
    }
    return found;
}

static bool walk(const struct grading *grading, const struct untouched_files *files, struct text below)
{
    struct arena *arena = grading->arena;
    struct directory_listing listing;
    if (!directory_list(arena, below.length == 0 ? files->root : directory_join(arena, files->root, below), &listing, grading->failure)) {
        return false;
    }
    for (size_t i = 0; i < listing.count; i++) {
        struct text path = layout_join(arena, below, listing.names[i]);
        const char *place = directory_join(arena, files->root, path);
        bool is_directory = !path_is_link(place) && directory_exists(place) && has_below(files, path);
        if (is_directory ? !walk(grading, files, path) : !text_set_has(&files->paths, path) && !refuse(grading, files, path)) {
            return false;
        }
    }
    return true;
}

bool untouched_require(const struct grading *grading, const struct untouched_files *files)
{
    struct arena scratch;
    size_t index = 0;
    if (files == NULL) {
        return true;
    }
    arena_open(&scratch);
    while (index < files->paths.count && is_untouched(&scratch, files, index)) {
        index++;
    }
    arena_close(&scratch);
    return index < files->paths.count ? refuse(grading, files, files->paths.items[index]) : walk(grading, files, text_of(""));
}
