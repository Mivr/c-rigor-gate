#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

enum { PLACE_CAPACITY = 4096, LINK_CAPACITY = 64 };

union function {
    void *found;
    int (*look)(const char *, struct stat *);
    int (*open)(const char *, int, ...);
    int (*openat)(int, const char *, int, ...);
    int (*access)(const char *, int);
    int (*fstat)(int, struct stat *);
    ssize_t (*read)(int, void *, size_t);
    ssize_t (*readlink)(const char *, char *, size_t);
    FILE *(*fopen)(const char *, const char *);
    DIR *(*opendir)(const char *);
    struct dirent *(*readdir)(DIR *);
};

static const char *part = NULL;
static const char *report = NULL;
static long wanted = 0;
static long count = 0;

__attribute__((constructor)) static void read_request(void)
{
    const char *number = getenv("FAIL_LOOK");
    part = getenv("FAIL_PART");
    report = getenv("FAIL_REPORT");
    wanted = number == NULL ? 0 : strtol(number, NULL, 10);
    if (wanted == 0 || part == NULL || report == NULL) {
        abort();
    }
    part = strdup(part);
    report = strdup(report);
    unsetenv("LD_PRELOAD");
}

static union function real(const char *name)
{
    union function function = {.found = dlsym(RTLD_NEXT, name)};
    if (function.found == NULL) {
        abort();
    }
    return function;
}

static void tell(const char *name, const char *path)
{
    static char line[PLACE_CAPACITY + LINK_CAPACITY];
    int descriptor = real("open").open(report, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    int length = snprintf(line, sizeof line, "%s %s", name, path);
    if (descriptor < 0 || length < 0 || write(descriptor, line, (size_t)length) != length) {
        abort();
    }
    close(descriptor);
}

static bool fails(const char *name, const char *path)
{
    if (strstr(path, part) == NULL || (++count != wanted && wanted > 0)) {
        return false;
    }
    tell(name, path);
    errno = EIO;
    return true;
}

static bool fails_behind(const char *name, int descriptor)
{
    static char where[PLACE_CAPACITY];
    char link[LINK_CAPACITY];
    snprintf(link, sizeof link, "/proc/self/fd/%d", descriptor);
    ssize_t length = real("readlink").readlink(link, where, sizeof where - 1);
    where[length < 0 ? 0 : length] = '\0';
    return fails(name, where);
}

static bool is_look(int flags)
{
    return (flags & O_ACCMODE) == O_RDONLY && (flags & O_CREAT) == 0;
}

static mode_t mode_after(int flags, va_list *rest)
{
    return (flags & O_CREAT) != 0 ? va_arg(*rest, mode_t) : 0;
}

int stat(const char *restrict path, struct stat *restrict status)
{
    return fails("stat", path) ? -1 : real("stat").look(path, status);
}

int lstat(const char *restrict path, struct stat *restrict status)
{
    return fails("lstat", path) ? -1 : real("lstat").look(path, status);
}

int fstat(int descriptor, struct stat *status)
{
    return fails_behind("fstat", descriptor) ? -1 : real("fstat").fstat(descriptor, status);
}

int access(const char *path, int mode)
{
    return fails("access", path) ? -1 : real("access").access(path, mode);
}

int open(const char *path, int flags, ...)
{
    va_list rest;
    va_start(rest, flags);
    mode_t mode = mode_after(flags, &rest);
    va_end(rest);
    return is_look(flags) && fails("open", path) ? -1 : real("open").open(path, flags, mode);
}

int openat(int directory, const char *path, int flags, ...)
{
    va_list rest;
    va_start(rest, flags);
    mode_t mode = mode_after(flags, &rest);
    va_end(rest);
    return is_look(flags) && fails("openat", path) ? -1 : real("openat").openat(directory, path, flags, mode);
}

ssize_t read(int descriptor, void *bytes, size_t capacity)
{
    return fails_behind("read", descriptor) ? -1 : real("read").read(descriptor, bytes, capacity);
}

ssize_t readlink(const char *restrict path, char *restrict target, size_t capacity)
{
    return fails("readlink", path) ? -1 : real("readlink").readlink(path, target, capacity);
}

FILE *fopen(const char *restrict path, const char *restrict mode)
{
    return mode[0] == 'r' && fails("fopen", path) ? NULL : real("fopen").fopen(path, mode);
}

DIR *opendir(const char *path)
{
    return fails("opendir", path) ? NULL : real("opendir").opendir(path);
}

struct dirent *readdir(DIR *stream)
{
    return fails_behind("readdir", dirfd(stream)) ? NULL : real("readdir").readdir(stream);
}
