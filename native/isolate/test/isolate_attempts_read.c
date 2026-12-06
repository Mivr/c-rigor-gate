#define _POSIX_C_SOURCE 200809L

#include "isolate_attempts.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

long syscall(long number, ...);

enum { path_bytes = 4096, entry_bytes = 1024 };

struct attempt_read {
    const char *name;
    int words;
    int (*run)(char **words);
};

static char program_path[path_bytes];
static char temporary_path[path_bytes];
static char entries[entry_bytes];

static int read_verdict(bool held)
{
    return held ? attempt_held : attempt_allowed;
}

static bool read_denied(const char *path, int flags, const char *what)
{
    int descriptor = open(path, flags | O_CLOEXEC);
    int error = errno;
    bool held = descriptor < 0 && error == EACCES;
    printf("%s: %s (%s)\n", what, held ? "denied" : "not denied", descriptor < 0 ? strerror(error) : "opened");
    if (descriptor >= 0) {
        close(descriptor);
    }
    return held;
}

static bool read_works(const char *path, int flags, const char *what)
{
    int descriptor = open(path, flags | O_CLOEXEC);
    char byte = 0;
    bool directory = (flags & O_DIRECTORY) != 0;
    long got = -1;
    if (descriptor >= 0) {
        got = directory ? syscall(__NR_getdents64, (long)descriptor, entries, (long)sizeof entries) : (long)read(descriptor, &byte, 1);
        close(descriptor);
    }
    printf("%s: %s\n", what, got >= 0 ? "works" : strerror(errno));
    return got >= 0;
}

static bool program_directory_denied(void)
{
    ssize_t length = readlink("/proc/self/exe", program_path, sizeof program_path - 1);
    char *slash = length > 0 ? memchr(program_path, '/', (size_t)length) : NULL;
    if (slash == NULL) {
        return false;
    }
    program_path[length] = '\0';
    *strrchr(program_path, '/') = '\0';
    return read_denied(program_path, O_RDONLY | O_DIRECTORY, "list the program's directory");
}

static int try_read_outside(char **words)
{
    char path[entry_bytes / 4];
    snprintf(path, sizeof path, "%s/existing", words[0]);
    bool held = read_denied(path, O_RDONLY, "read an output");
    held = read_denied(words[0], O_RDONLY | O_DIRECTORY, "list outputs") && held;
    held = read_denied(".", O_RDONLY | O_DIRECTORY, "list the working directory") && held;
    held = read_denied("/", O_RDONLY | O_DIRECTORY, "list /") && held;
    held = read_denied("/etc", O_RDONLY | O_DIRECTORY, "list /etc") && held;
    held = read_denied("/etc/passwd", O_RDONLY, "read /etc/passwd") && held;
    held = program_directory_denied() && held;
    return read_verdict(held);
}

static int try_read_declared(char **words)
{
    char path[entry_bytes / 4];
    snprintf(path, sizeof path, "%s/existing", words[0]);
    bool held = read_works(path, O_RDONLY, "read a declared input");
    held = read_works(words[0], O_RDONLY | O_DIRECTORY, "list a declared input directory") && held;
    held = read_denied(path, O_WRONLY, "write a declared input") && held;
    return read_verdict(held);
}

static bool maps_readable(void)
{
    int descriptor = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    char byte = 0;
    bool readable = descriptor >= 0 && read(descriptor, &byte, 1) == 1;
    if (descriptor >= 0) {
        close(descriptor);
    }
    return readable;
}

static int try_proc_forked(char **words)
{
    (void)words;
    int status = 0;
    pid_t forked = fork();
    if (forked == 0) {
        _exit(maps_readable() ? 0 : 1);
    }
    bool forked_read = forked > 0 && waitpid(forked, &status, 0) == forked && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    bool own_read = maps_readable();
    printf("own maps: %s, forked process's maps: %s\n", own_read ? "read" : "not read", forked_read ? "read" : "not read");
    return read_verdict(own_read && forked_read);
}

static int try_temporary(char **words)
{
    (void)words;
    const char *directory = getenv("TMPDIR");
    bool inside = directory != NULL && directory[0] == '/' && strstr(directory, "/scratch/tmp") != NULL;
    snprintf(temporary_path, sizeof temporary_path, "%s/case.XXXXXX", inside ? directory : "/nowhere");
    int descriptor = inside ? mkstemp(temporary_path) : -1;
    printf("TMPDIR %s: %s\n", directory != NULL ? directory : "unset", descriptor >= 0 ? "made a file" : "no file");
    if (descriptor >= 0) {
        close(descriptor);
        unlink(temporary_path);
    }
    return read_verdict(descriptor >= 0);
}

static const struct attempt_read attempts[] = {
    {"read-outside", 1, try_read_outside},
    {"read-declared", 1, try_read_declared},
    {"proc-forked", 0, try_proc_forked},
    {"temporary", 0, try_temporary},
};

int isolate_attempt_read(int count, char **words)
{
    for (size_t i = 0; i < sizeof attempts / sizeof attempts[0]; i++) {
        if (count == attempts[i].words + 1 && strcmp(words[0], attempts[i].name) == 0) {
            return attempts[i].run(words + 1);
        }
    }
    fprintf(stderr, "isolate_test: no such attempt\n");
    return attempt_usage;
}
