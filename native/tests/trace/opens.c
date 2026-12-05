#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

enum { LINE_CAPACITY = 8200, PLACE_CAPACITY = 4096 };

union function {
    void *found;
    int (*open)(const char *, int, ...);
    int (*openat)(int, const char *, int, ...);
    int (*access)(const char *, int);
    int (*stat)(const char *, struct stat *);
    ssize_t (*readlink)(const char *, char *, size_t);
    FILE *(*fopen)(const char *, const char *);
    DIR *(*opendir)(const char *);
    pid_t (*fork)(void);
};

static union function real(const char *name)
{
    union function function = {.found = dlsym(RTLD_NEXT, name)};
    if (function.found == NULL) {
        abort();
    }
    return function;
}

static void keep(const char *name, const char *directory, const char *path)
{
    static char line[LINE_CAPACITY];
    const char *log = getenv("TRACE_OPENS");
    int descriptor = log == NULL ? -1 : real("open").open(log, O_WRONLY | O_APPEND | O_CLOEXEC);
    int length = snprintf(line, sizeof line, "%s %s%s%s\n", name, directory, directory[0] == '\0' ? "" : "/", path);
    if (descriptor < 0 || length < 0 || (size_t)length >= sizeof line || write(descriptor, line, (size_t)length) != length) {
        abort();
    }
    close(descriptor);
}

static mode_t mode_after(int flags, va_list *rest)
{
    return (flags & O_CREAT) != 0 ? va_arg(*rest, mode_t) : 0;
}

int open(const char *path, int flags, ...)
{
    va_list rest;
    va_start(rest, flags);
    mode_t mode = mode_after(flags, &rest);
    va_end(rest);
    keep("open", "", path);
    return real("open").open(path, flags, mode);
}

int openat(int directory, const char *path, int flags, ...)
{
    char link[64];
    static char where[PLACE_CAPACITY];
    where[0] = '\0';
    va_list rest;
    va_start(rest, flags);
    mode_t mode = mode_after(flags, &rest);
    va_end(rest);
    if (directory != AT_FDCWD && path[0] != '/') {
        snprintf(link, sizeof link, "/proc/self/fd/%d", directory);
        ssize_t length = real("readlink").readlink(link, where, sizeof where - 1);
        if (length < 0) {
            abort();
        }
        where[length] = '\0';
    }
    keep("openat", where, path);
    return real("openat").openat(directory, path, flags, mode);
}

int access(const char *path, int mode)
{
    keep("access", "", path);
    return real("access").access(path, mode);
}

int stat(const char *restrict path, struct stat *restrict status)
{
    keep("stat", "", path);
    return real("stat").stat(path, status);
}

int lstat(const char *restrict path, struct stat *restrict status)
{
    keep("lstat", "", path);
    return real("lstat").stat(path, status);
}

ssize_t readlink(const char *restrict path, char *restrict target, size_t capacity)
{
    keep("readlink", "", path);
    return real("readlink").readlink(path, target, capacity);
}

FILE *fopen(const char *restrict path, const char *restrict mode)
{
    keep("fopen", "", path);
    return real("fopen").fopen(path, mode);
}

DIR *opendir(const char *path)
{
    keep("opendir", "", path);
    return real("opendir").opendir(path);
}

pid_t fork(void)
{
    keep("fork", "", "a-process");
    return real("fork").fork();
}
