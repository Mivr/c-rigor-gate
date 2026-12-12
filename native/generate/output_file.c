#define _POSIX_C_SOURCE 200809L

#include "output_file.h"

#include "encode_error.h"
#include "file_io.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

enum { OUTPUT_MODE = 0666 };

static bool write_and_close(int descriptor, struct text contents)
{
    if (!file_write_all(descriptor, contents)) {
        int problem = errno;
        close(descriptor);
        errno = problem;
        return false;
    }
    return close(descriptor) == 0;
}

static bool written(struct arena *arena, int descriptor, struct text contents, struct failure *failure)
{
    return write_and_close(descriptor, contents) || file_os_error(arena, errno, NULL, failure);
}

bool output_file_write(struct arena *arena, const char *path, struct text contents, struct failure *failure)
{
    int descriptor = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, OUTPUT_MODE);
    if (descriptor < 0) {
        return file_os_error(arena, errno, path, failure);
    }
    return written(arena, descriptor, contents, failure);
}

bool output_file_write_fresh(struct arena *arena, const char *path, struct text contents, struct failure *failure)
{
    if (unlink(path) != 0 && errno != ENOENT) {
        return file_os_error(arena, errno, path, failure);
    }
    int descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, OUTPUT_MODE);
    if (descriptor < 0) {
        return file_os_error(arena, errno, path, failure);
    }
    return written(arena, descriptor, contents, failure);
}

static const struct codec ascii = {"ascii", 128};

bool output_file_write_ascii(struct arena *arena, const char *path, struct text contents, struct failure *failure)
{
    size_t start = 0;
    while (start < contents.length && (contents.bytes[start] & 0x80) == 0) {
        start++;
    }
    if (start == contents.length) {
        return output_file_write(arena, path, contents, failure);
    }
    return output_file_write(arena, path, text_of(""), failure) && encode_error_refuse(arena, ascii, contents, failure);
}
