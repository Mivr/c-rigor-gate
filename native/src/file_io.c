#define _POSIX_C_SOURCE 200809L

#include "file_io.h"

#include "buffer.h"
#include "look.h"
#include "native_text.h"
#include "pyrepr.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct error_kind {
    int error_number;
    const char *kind;
};

static const struct error_kind error_kinds[] = {
    {ENOENT, "FileNotFoundError"}, {EACCES, "PermissionError"},   {EPERM, "PermissionError"},
    {EISDIR, "IsADirectoryError"}, {ENOTDIR, "NotADirectoryError"}, {EEXIST, "FileExistsError"},
};

static const char *error_kind(int error_number)
{
    for (size_t i = 0; i < sizeof error_kinds / sizeof error_kinds[0]; i++) {
        if (error_kinds[i].error_number == error_number) {
            return error_kinds[i].kind;
        }
    }
    return "OSError";
}

static void start_os_message(struct buffer *message, int error_number)
{
    buffer_add_string(message, "[Errno ");
    buffer_add_signed(message, error_number);
    buffer_add_string(message, "] ");
    buffer_add_string(message, strerror(error_number));
}

bool file_os_error(struct arena *arena, int error_number, const char *path, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    start_os_message(&message, error_number);
    if (path != NULL) {
        buffer_add_string(&message, ": ");
        pyrepr_text(&message, native_text_decode(arena, path));
    }
    return failure_raise(failure, error_kind(error_number), buffer_text(&message));
}

struct atomic_write {
    struct arena *arena;
    const char *path;
    char *temporary;
    struct failure *failure;
};

static bool rename_error(const struct atomic_write *write, int error_number)
{
    struct buffer message;
    buffer_start(&message, write->arena);
    start_os_message(&message, error_number);
    buffer_add_string(&message, ": ");
    pyrepr_text(&message, native_text_decode(write->arena, write->temporary));
    buffer_add_string(&message, " -> ");
    pyrepr_text(&message, native_text_decode(write->arena, write->path));
    return failure_raise(write->failure, error_kind(error_number), buffer_text(&message));
}

enum { READ_CHUNK = 1 << 16 };

static size_t first_chunk(int descriptor)
{
    struct stat status;
    bool sized = fstat(descriptor, &status) == 0 && S_ISREG(status.st_mode);
    return sized ? (size_t)status.st_size + 1 : READ_CHUNK;
}

static bool read_all(struct buffer *out, int descriptor)
{
    size_t chunk = first_chunk(descriptor);
    for (;;) {
        ssize_t count = read(descriptor, buffer_reserve(out, chunk), chunk);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return count == 0;
        }
        buffer_commit(out, (size_t)count);
        chunk = (size_t)count < chunk ? chunk - (size_t)count : READ_CHUNK;
    }
}

bool file_read_descriptor(struct arena *arena, int descriptor, struct text *contents)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    bool read = read_all(&out, descriptor);
    *contents = buffer_text(&out);
    return read;
}

int file_try_read(struct arena *arena, const char *path, struct text *contents)
{
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return errno;
    }
    struct stat status;
    int problem = fstat(descriptor, &status) != 0 ? errno : S_ISDIR(status.st_mode) ? EISDIR : 0;
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    if (problem == 0 && !read_all(&out, descriptor)) {
        problem = errno;
    }
    close(descriptor);
    buffer_trim(&out);
    *contents = buffer_text(&out);
    return problem;
}

bool file_read(struct arena *arena, const char *path, struct text *contents, struct failure *failure)
{
    int problem = file_try_read(arena, path, contents);
    return problem == 0 || file_os_error(arena, problem, path, failure);
}

struct path_parts {
    struct text *parts;
    size_t count;
};

static void add_path_part(struct path_parts *kept, struct text part)
{
    if (part.length == 0 || text_is(part, ".")) {
        return;
    }
    if (text_is(part, "..")) {
        kept->count -= kept->count > 0 ? 1 : 0;
        return;
    }
    kept->parts[kept->count++] = part;
}

static void split_path(struct text path, struct path_parts *kept)
{
    size_t start = 0;
    for (size_t i = 0; i <= path.length; i++) {
        if (i == path.length || path.bytes[i] == '/') {
            struct text part = {path.bytes + start, i - start};
            add_path_part(kept, part);
            start = i + 1;
        }
    }
}

static struct text absolute_path(struct arena *arena, const char *path, struct failure *failure)
{
    struct text directory = {"", 0};
    if (path[0] != '/' && !file_current_directory(arena, &directory, failure)) {
        return (struct text){NULL, 0};
    }
    struct buffer joined;
    buffer_start(&joined, arena);
    buffer_add_text(&joined, directory);
    buffer_add_byte(&joined, '/');
    buffer_add_string(&joined, path);
    return buffer_text(&joined);
}

static char *temporary_template(struct arena *arena, const char *path, struct failure *failure)
{
    struct text absolute = absolute_path(arena, path, failure);
    if (absolute.bytes == NULL) {
        return NULL;
    }
    struct path_parts kept = {arena_allocate(arena, (absolute.length + 1) * sizeof *kept.parts), 0};
    split_path(absolute, &kept);
    bool two_slashes = path[0] == '/' && path[1] == '/' && path[2] != '/';
    struct buffer name;
    buffer_start(&name, arena);
    buffer_add_string(&name, two_slashes ? "/" : "");
    for (size_t i = 0; i + 1 < kept.count; i++) {
        buffer_add_byte(&name, '/');
        buffer_add_text(&name, kept.parts[i]);
    }
    buffer_add_string(&name, "/.rigor-XXXXXX");
    return name.bytes;
}

bool file_write_all(int descriptor, struct text contents)
{
    size_t written = 0;
    while (written < contents.length) {
        ssize_t count = write(descriptor, contents.bytes + written, contents.length - written);
        if (count < 0 && errno != EINTR) {
            return false;
        }
        written += count > 0 ? (size_t)count : 0;
    }
    return true;
}

static bool fill_temporary(const struct atomic_write *write, int descriptor, struct text contents)
{
    if (!file_write_all(descriptor, contents)) {
        int problem = errno;
        close(descriptor);
        return file_os_error(write->arena, problem, NULL, write->failure);
    }
    if (fchmod(descriptor, 0644) != 0) {
        int problem = errno;
        close(descriptor);
        return file_os_error(write->arena, problem, write->temporary, write->failure);
    }
    if (close(descriptor) != 0) {
        return file_os_error(write->arena, errno, NULL, write->failure);
    }
    return true;
}

bool file_write_atomic(struct arena *arena, const char *path, struct text contents, struct failure *failure)
{
    struct atomic_write write = {arena, path, temporary_template(arena, path, failure), failure};
    if (write.temporary == NULL) {
        return false;
    }
    int descriptor = mkstemp(write.temporary);
    if (descriptor < 0) {
        return file_os_error(arena, errno, write.temporary, failure);
    }
    if (!fill_temporary(&write, descriptor, contents)) {
        unlink(write.temporary);
        return false;
    }
    if (rename(write.temporary, path) != 0) {
        int problem = errno;
        unlink(write.temporary);
        return rename_error(&write, problem);
    }
    return true;
}

bool file_remove_if_present(struct arena *arena, const char *path, struct failure *failure)
{
    if (unlink(path) == 0 || errno == ENOENT) {
        return true;
    }
    return file_os_error(arena, errno, path, failure);
}

bool file_is_regular(const char *path)
{
    struct stat status;
    return look_behind(path, &status) && S_ISREG(status.st_mode);
}

bool file_exceeds(const char *path, size_t limit)
{
    struct stat status;
    return look_behind(path, &status) && status.st_size > 0 && (size_t)status.st_size > limit;
}

bool file_current_directory(struct arena *arena, struct text *directory, struct failure *failure)
{
    enum { PATH_CAPACITY = 4096 };
    char *bytes = arena_allocate(arena, PATH_CAPACITY);
    if (getcwd(bytes, PATH_CAPACITY) == NULL) {
        return file_os_error(arena, errno, NULL, failure);
    }
    *directory = text_of(bytes);
    return true;
}
