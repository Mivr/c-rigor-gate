#define _POSIX_C_SOURCE 200809L

#include "bundle_copy.h"

#include "directory.h"
#include "files.h"
#include "native_text.h"
#include "work.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct tree_copy {
    struct pyaccess access;
    struct copied_file tree;
    const char *what;
    struct list pending;
};

struct shown_name {
    struct text native;
    struct text shown;
};

static bool refuse(const struct tree_copy *copy, const char *why, const char *path)
{
    struct buffer message;
    buffer_start(&message, copy->access.arena);
    buffer_add_string(&message, copy->what);
    buffer_add_string(&message, why);
    buffer_add_text(&message, native_text_decode(copy->access.arena, path));
    return pyaccess_raise(copy->access, "InternalError", buffer_text(&message));
}

static bool mode_of(const struct tree_copy *copy, const char *path, mode_t *mode)
{
    struct stat status;
    if (lstat(path, &status) != 0) {
        return file_os_error(copy->access.arena, errno, path, copy->access.failure);
    }
    *mode = status.st_mode;
    return true;
}

static bool read_regular(const struct tree_copy *copy, const char *source, struct arena *scratch, struct text *bytes)
{
    int descriptor = open(source, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (descriptor < 0) {
        return file_os_error(copy->access.arena, errno, source, copy->access.failure);
    }
    struct stat status;
    bool known = fstat(descriptor, &status) == 0;
    bool regular = known && S_ISREG(status.st_mode);
    bool read = regular && file_read_descriptor(scratch, descriptor, bytes);
    int problem = errno;
    close(descriptor);
    if (known && !regular) {
        return refuse(copy, ": not a regular file: ", source);
    }
    return read || file_os_error(copy->access.arena, problem, NULL, copy->access.failure);
}

static bool copy_regular(const struct tree_copy *copy, struct copied_file file)
{
    struct arena scratch;
    struct text bytes = {"", 0};
    arena_open(&scratch);
    bool copied = read_regular(copy, file.source, &scratch, &bytes) &&
                  files_create(copy->access.arena, file.destination, bytes, copy->access.failure);
    arena_close(&scratch);
    return copied;
}

static bool copy_child(struct tree_copy *copy, const char *child)
{
    struct arena *arena = copy->access.arena;
    struct copied_file file = {directory_join(arena, copy->tree.source, text_of(child)), directory_join(arena, copy->tree.destination, text_of(child))};
    mode_t mode = 0;
    if (!mode_of(copy, file.source, &mode)) {
        return false;
    }
    if (S_ISDIR(mode)) {
        list_add_text(arena, &copy->pending, text_of(child));
        return files_make_directory(arena, file.destination, copy->access.failure);
    }
    if (S_ISREG(mode)) {
        return copy_regular(copy, file);
    }
    return refuse(copy, S_ISLNK(mode) ? ": symlink " : ": special file ", child);
}

static int compare_shown(const void *left, const void *right)
{
    return text_compare(((const struct shown_name *)left)->shown, ((const struct shown_name *)right)->shown);
}

static struct shown_name *sorted_names(struct arena *arena, const struct directory_listing *listing)
{
    struct shown_name *names = arena_allocate(arena, (listing->count + 1) * sizeof *names);
    for (size_t i = 0; i < listing->count; i++) {
        struct text native = listing->names[i];
        names[i] = (struct shown_name){native, native_text_decode(arena, arena_copy(arena, native.bytes, native.length))};
    }
    qsort(names, listing->count, sizeof *names, compare_shown);
    return names;
}

static bool copy_directory(struct tree_copy *copy, struct text directory)
{
    struct arena *arena = copy->access.arena;
    struct directory_listing listing;
    if (!directory_list(arena, directory_join(arena, copy->tree.source, directory), &listing, copy->access.failure)) {
        return false;
    }
    const struct shown_name *names = sorted_names(arena, &listing);
    const char *parent = arena_copy(arena, directory.bytes, directory.length);
    for (size_t i = 0; i < listing.count; i++) {
        struct text name = names[i].native;
        const char *child = directory.length > 0 ? directory_join(arena, parent, name) : arena_copy(arena, name.bytes, name.length);
        if (!copy_child(copy, child)) {
            return false;
        }
    }
    return true;
}

static bool copy_all(struct tree_copy *copy)
{
    mode_t mode = 0;
    if (!mode_of(copy, copy->tree.source, &mode)) {
        return false;
    }
    if (!S_ISDIR(mode)) {
        return refuse(copy, " is not a directory (or is a symlink): ", copy->tree.source);
    }
    if (!files_make_directory(copy->access.arena, copy->tree.destination, copy->access.failure)) {
        return false;
    }
    list_add_text(copy->access.arena, &copy->pending, text_of(""));
    while (copy->pending.count > 0) {
        struct text directory = list_text(&copy->pending, copy->pending.count - 1);
        copy->pending.count--;
        if (!copy_directory(copy, directory)) {
            return false;
        }
    }
    return true;
}

bool bundle_copy_tree(struct pyaccess access, struct copied_file tree, const char *what)
{
    struct failure inner;
    failure_clear(&inner);
    struct tree_copy copy = {{access.arena, &inner}, tree, what, {NULL, 0, 0}};
    if (copy_all(&copy)) {
        return true;
    }
    if (strcmp(inner.kind, "InternalError") == 0) {
        return pyaccess_raise(access, inner.kind, inner.message);
    }
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, what);
    buffer_add_string(&message, ": cannot copy ");
    buffer_add_text(&message, native_text_decode(access.arena, tree.source));
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, inner.message);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}
