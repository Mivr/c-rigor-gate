#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

long syscall(long number, ...);

enum { line_bytes = 128, stat_bytes = 320, path_bytes = 32, microseconds = 1000000, milliseconds = 1000 };

struct process_entry {
    pid_t process;
    pid_t parent;
    pid_t session;
};

static bool read_line(const char *path, char *line, size_t size)
{
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return false;
    }
    ssize_t count = read(descriptor, line, size - 1);
    close(descriptor);
    if (count <= 0) {
        return false;
    }
    line[count] = '\0';
    return true;
}

static pid_t numeric_name(const char *name)
{
    char *end = NULL;
    long value = strtol(name, &end, 10);
    return end != name && *end == '\0' && value > 0 ? (pid_t)value : 0;
}

static bool read_entry(pid_t process, struct process_entry *entry)
{
    char path[path_bytes];
    char line[line_bytes];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)process);
    const char *after = read_line(path, line, sizeof line) ? strrchr(line, ')') : NULL;
    char state = 0;
    int parent = 0;
    int group = 0;
    int session = 0;
    if (after == NULL || sscanf(after + 1, " %c %d %d %d", &state, &parent, &group, &session) != 4) {
        return false;
    }
    *entry = (struct process_entry){process, (pid_t)parent, (pid_t)session};
    return true;
}

static void kill_members(pid_t session, pid_t self)
{
    DIR *stream = opendir("/proc");
    if (stream == NULL) {
        return;
    }
    struct dirent *found = NULL;
    while ((found = readdir(stream)) != NULL) {
        struct process_entry entry;
        pid_t process = numeric_name(found->d_name);
        bool known = process > 0 && process != self && read_entry(process, &entry);
        if (known && (entry.session == session || entry.parent == self)) {
            kill(process, SIGKILL);
        }
    }
    closedir(stream);
}

struct process_time {
    pid_t parent;
    pid_t session;
    long long ticks;
};

static bool read_time(pid_t process, struct process_time *usage)
{
    char path[path_bytes];
    char line[stat_bytes];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)process);
    const char *after = read_line(path, line, sizeof line) ? strrchr(line, ')') : NULL;
    int parent = 0;
    int session = 0;
    long long spent[4] = {0, 0, 0, 0};
    if (after == NULL || sscanf(after + 1, " %*c %d %*d %d %*d %*d %*u %*u %*u %*u %*u %lld %lld %lld %lld",
                                &parent, &session, &spent[0], &spent[1], &spent[2], &spent[3]) != 6) {
        return false;
    }
    *usage = (struct process_time){(pid_t)parent, (pid_t)session, spent[0] + spent[1] + spent[2] + spent[3]};
    return true;
}

long isolate_tree_cpu_ms(pid_t session)
{
    DIR *stream = opendir("/proc");
    pid_t self = getpid();
    long long ticks = 0;
    struct dirent *found = NULL;
    while (stream != NULL && (found = readdir(stream)) != NULL) {
        struct process_time usage;
        pid_t process = numeric_name(found->d_name);
        bool known = process > 0 && process != self && read_time(process, &usage);
        ticks += known && (usage.session == session || usage.parent == self) ? usage.ticks : 0;
    }
    if (stream != NULL) {
        closedir(stream);
    }
    long per_second = sysconf(_SC_CLK_TCK);
    return per_second > 0 ? (long)(ticks * milliseconds / per_second) : 0;
}

void isolate_tree_adopt(void)
{
    prctl(PR_SET_CHILD_SUBREAPER, 1L, 0L, 0L, 0L);
}

static void add_time(struct timeval *total, struct timeval more)
{
    total->tv_sec += more.tv_sec;
    total->tv_usec += more.tv_usec;
    if (total->tv_usec >= microseconds) {
        total->tv_sec += 1;
        total->tv_usec -= microseconds;
    }
}

static void add_usage(struct rusage *total, const struct rusage *more)
{
    add_time(&total->ru_utime, more->ru_utime);
    add_time(&total->ru_stime, more->ru_stime);
    total->ru_maxrss = more->ru_maxrss > total->ru_maxrss ? more->ru_maxrss : total->ru_maxrss;
    total->ru_minflt += more->ru_minflt;
    total->ru_majflt += more->ru_majflt;
    total->ru_inblock += more->ru_inblock;
    total->ru_oublock += more->ru_oublock;
    total->ru_nvcsw += more->ru_nvcsw;
    total->ru_nivcsw += more->ru_nivcsw;
}

static pid_t reap_one(int options, struct rusage *usage)
{
    struct rusage one;
    memset(&one, 0, sizeof one);
    long reaped = syscall(__NR_wait4, -1L, NULL, (long)options, &one);
    if (reaped > 0) {
        add_usage(usage, &one);
    }
    return (pid_t)reaped;
}

void isolate_tree_end(pid_t session, struct rusage *usage)
{
    pid_t self = getpid();
    kill(-session, SIGKILL);
    for (;;) {
        pid_t reaped = reap_one(WNOHANG, usage);
        if (reaped < 0 && errno != EINTR) {
            return;
        }
        if (reaped == 0) {
            kill_members(session, self);
            reap_one(0, usage);
        }
    }
}
