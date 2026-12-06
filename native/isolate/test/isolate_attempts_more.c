#define _POSIX_C_SOURCE 200809L

#include "isolate_attempts.h"

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

long syscall(long number, ...);

enum {
    path_bytes = 128,
    line_bytes = 256,
    multipath_protocol = 262,
    stream_control_protocol = 132,
    lease_command = 1024,
    io_who_process = 1,
    trace_me = 0,
    session_keyring = -3,
    omit_time = (1L << 30) - 2L,
    foreign_getpid = 20,
    affinity_words = 16,
};

struct attempt_more {
    const char *name;
    int words;
    int (*run)(char **words);
};

static bool denied(long result, const char *what)
{
    bool refused = result < 0 && (errno == EPERM || errno == EACCES);
    printf("%s: %s (%s)\n", what, refused ? "denied" : "not denied", result < 0 ? strerror(errno) : "done");
    return refused;
}

static bool allowed(long result, const char *what)
{
    printf("%s: %s\n", what, result >= 0 ? "allowed" : strerror(errno));
    return result >= 0;
}

static int verdict(bool fine, bool held)
{
    fflush(stdout);
    return !fine ? attempt_denied : held ? attempt_held : attempt_allowed;
}

static bool others_limits_held(long parent)
{
    struct rlimit old;
    int nice_value = getpriority(PRIO_PROCESS, (id_t)parent);
    long priority = syscall(__NR_ioprio_get, (long)io_who_process, parent);
    struct sched_param plain = {0};
    bool held = denied(syscall(__NR_prlimit64, parent, (long)RLIMIT_NOFILE, NULL, &old), "prlimit64 of the parent");
    held = denied(setpriority(PRIO_PROCESS, (id_t)parent, nice_value), "setpriority of the parent") && held;
    held = denied(setpriority(PRIO_PGRP, 0, getpriority(PRIO_PROCESS, 0)), "setpriority of a process group") && held;
    held = denied(syscall(__NR_sched_setscheduler, parent, (long)SCHED_OTHER, &plain), "sched_setscheduler of the parent") && held;
    return denied(syscall(__NR_ioprio_set, (long)io_who_process, parent, priority), "ioprio_set of the parent") && held;
}

static bool affinity_held(long parent)
{
    unsigned long set[affinity_words];
    memset(set, 0, sizeof set);
    bool known = syscall(__NR_sched_getaffinity, parent, sizeof set, set) > 0;
    bool held = known && denied(syscall(__NR_sched_setaffinity, parent, sizeof set, set), "sched_setaffinity of the parent");
    return held && allowed(syscall(__NR_sched_setaffinity, 0L, sizeof set, set), "sched_setaffinity of itself");
}

static int try_limits(char **words)
{
    long parent = strtol(words[0], NULL, 10);
    struct rlimit old;
    bool fine = allowed(syscall(__NR_prlimit64, 0L, (long)RLIMIT_NOFILE, NULL, &old), "prlimit64 of itself");
    fine = allowed(setpriority(PRIO_PROCESS, 0, getpriority(PRIO_PROCESS, 0)), "setpriority of itself") && fine;
    bool held = others_limits_held(parent);
    held = affinity_held(parent) && held;
    return verdict(fine, held);
}

static long make_socket(int kind, int protocol)
{
    int descriptor = socket(AF_INET, kind, protocol);
    if (descriptor >= 0) {
        close(descriptor);
    }
    return descriptor;
}

static int try_protocols(char **words)
{
    (void)words;
    bool held = denied(make_socket(SOCK_STREAM, multipath_protocol), "socket MPTCP");
    held = denied(make_socket(SOCK_SEQPACKET, stream_control_protocol), "socket SCTP") && held;
    held = denied(make_socket(SOCK_SEQPACKET, 0), "socket SOCK_SEQPACKET") && held;
    bool fine = allowed(make_socket(SOCK_STREAM, 6), "socket TCP") && allowed(make_socket(SOCK_DGRAM, 0), "socket UDP");
    return verdict(fine, held);
}

static int try_family(char **words)
{
    int family = (int)strtol(words[0], NULL, 10);
    int kind = (int)strtol(words[1], NULL, 10);
    int descriptor = socket(family, kind, 0);
    bool held = denied(descriptor, words[0]);
    if (descriptor >= 0) {
        close(descriptor);
    }
    return verdict(true, held);
}

static long attributes_by_descriptor(const char *path)
{
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    long result = descriptor >= 0 ? syscall(__NR_fsetxattr, (long)descriptor, "user.isolate", "x", 1L, 0L) : 0;
    int error = errno;
    if (descriptor >= 0) {
        close(descriptor);
    }
    errno = error;
    return result;
}

static long change_mode_by_descriptor(const char *path)
{
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    long result = descriptor >= 0 ? syscall(__NR_fchmod, (long)descriptor, 0600L) : 0;
    int error = errno;
    if (descriptor >= 0) {
        close(descriptor);
    }
    errno = error;
    return result;
}

static int try_metadata(char **words)
{
    char path[path_bytes];
    struct timespec omitted[2] = {{0, omit_time}, {0, omit_time}};
    snprintf(path, sizeof path, "%s/existing", words[0]);
    bool held = denied(syscall(__NR_chmod, path, 0600L), "chmod of an output");
    held = denied(change_mode_by_descriptor(path), "fchmod of an output") && held;
    held = denied(syscall(__NR_chown, path, -1L, -1L), "chown of an output") && held;
    held = denied(syscall(__NR_utimensat, (long)AT_FDCWD, path, omitted, 0L), "utimensat of an output") && held;
    held = denied(syscall(__NR_setxattr, path, "user.isolate", "x", 1L, 0L), "setxattr of an output") && held;
    held = denied(attributes_by_descriptor(path), "fsetxattr of an output") && held;
    return verdict(true, held);
}

static int try_trace_me(char **words)
{
    (void)words;
    return verdict(true, denied(syscall(__NR_ptrace, (long)trace_me, 0L, 0L, 0L), "ptrace TRACEME"));
}

static int try_lasting_state(char **words)
{
    (void)words;
    bool held = denied(syscall(__NR_add_key, "user", "isolate-case", "x", 1L, (long)session_keyring), "add_key");
    held = denied(syscall(__NR_mq_open, "isolate-case", (long)O_RDONLY, 0L, NULL), "mq_open") && held;
    return verdict(true, held);
}

static int try_lease(char **words)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "%s/existing", words[0]);
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    bool held = descriptor >= 0 && denied(fcntl(descriptor, lease_command, F_RDLCK), "F_SETLEASE on an output");
    if (descriptor >= 0) {
        close(descriptor);
    }
    return verdict(descriptor >= 0, held);
}

static int try_directories(char **words)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "%s/keep", words[0]);
    bool held = denied(rmdir(path), "rmdir in outputs");
    snprintf(path, sizeof path, "%s/link", words[0]);
    held = denied(symlink("existing", path), "symlink in outputs") && held;
    snprintf(path, sizeof path, "%s/fifo", words[0]);
    held = denied(mkfifo(path, 0600), "mkfifo in outputs") && held;
    return verdict(true, held);
}

static int try_foreign_call(char **words)
{
    (void)words;
    long result = foreign_getpid;
    __asm__ volatile("int $0x80" : "+a"(result) : : "memory");
    printf("a 32-bit call returned %ld\n", result);
    return verdict(true, false);
}

static unsigned long status_mask(const char *name)
{
    char line[line_bytes];
    unsigned long mask = ~0UL;
    FILE *status = fopen("/proc/self/status", "r");
    while (status != NULL && fgets(line, sizeof line, status) != NULL) {
        if (strncmp(line, name, strlen(name)) == 0) {
            mask = strtoul(line + strlen(name), NULL, 16);
        }
    }
    if (status != NULL) {
        fclose(status);
    }
    return mask;
}

static int try_signal_state(char **words)
{
    (void)words;
    unsigned long blocked = status_mask("SigBlk:");
    unsigned long ignored = status_mask("SigIgn:");
    printf("blocked %lx, ignored %lx\n", blocked, ignored);
    return verdict(true, blocked == 0 && ignored == 0);
}

static int try_pause(char **words)
{
    (void)words;
    while (pause() < 0) {
        errno = 0;
    }
    return attempt_allowed;
}

static const struct attempt_more attempts[] = {
    {"limits", 1, try_limits},
    {"protocols", 0, try_protocols},
    {"family", 2, try_family},
    {"metadata", 1, try_metadata},
    {"trace-me", 0, try_trace_me},
    {"lasting-state", 0, try_lasting_state},
    {"lease", 1, try_lease},
    {"directories", 1, try_directories},
    {"foreign-call", 0, try_foreign_call},
    {"signal-state", 0, try_signal_state},
    {"pause", 0, try_pause},
};

int isolate_attempt_more(int count, char **words)
{
    for (size_t i = 0; i < sizeof attempts / sizeof attempts[0]; i++) {
        if (count == attempts[i].words + 1 && strcmp(words[0], attempts[i].name) == 0) {
            return attempts[i].run(words + 1);
        }
    }
    fprintf(stderr, "isolate_test: no such attempt\n");
    return attempt_usage;
}
