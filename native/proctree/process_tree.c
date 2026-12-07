#define _POSIX_C_SOURCE 200809L

#include "process_tree.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

long syscall(long number, ...);

enum { LINE_BYTES = 256, PATH_BYTES = 64, MICROSECONDS = 1000000, END_ROUNDS = 128, ROUND_NANOSECONDS = 100000000 };

static const double nanoseconds = 1e9;

struct process_entry {
    pid_t process;
    pid_t parent;
    pid_t session;
};

struct tree_visit {
    pid_t session;
    pid_t self;
    double waited;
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
    char path[PATH_BYTES];
    char line[LINE_BYTES];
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

static bool each_process(void (*visit)(const struct process_entry *, struct tree_visit *), struct tree_visit *context)
{
    DIR *stream = opendir("/proc");
    if (stream == NULL) {
        return false;
    }
    struct dirent *found = NULL;
    while ((found = readdir(stream)) != NULL) {
        struct process_entry entry;
        pid_t process = numeric_name(found->d_name);
        if (process > 0 && read_entry(process, &entry)) {
            visit(&entry, context);
        }
    }
    closedir(stream);
    return true;
}

static double task_waited(pid_t process, pid_t task)
{
    char path[PATH_BYTES];
    char line[LINE_BYTES];
    double running = 0;
    double waiting = 0;
    snprintf(path, sizeof path, "/proc/%d/task/%d/schedstat", (int)process, (int)task);
    if (!read_line(path, line, sizeof line) || sscanf(line, "%lf %lf", &running, &waiting) != 2) {
        return 0;
    }
    return waiting / nanoseconds;
}

static void add_waited(const struct process_entry *entry, struct tree_visit *context)
{
    char path[PATH_BYTES];
    snprintf(path, sizeof path, "/proc/%d/task", (int)entry->process);
    DIR *stream = entry->session == context->session ? opendir(path) : NULL;
    if (stream == NULL) {
        return;
    }
    struct dirent *found = NULL;
    while ((found = readdir(stream)) != NULL) {
        pid_t task = numeric_name(found->d_name);
        double waited = task > 0 ? task_waited(entry->process, task) : 0;
        context->waited = waited > context->waited ? waited : context->waited;
    }
    closedir(stream);
}

static void kill_member(const struct process_entry *entry, struct tree_visit *context)
{
    bool member = (context->session > 0 && entry->session == context->session) || entry->parent == context->self;
    if (member && entry->process != context->self) {
        kill(entry->process, SIGKILL);
    }
}

bool process_tree_adopt(void)
{
    return prctl(PR_SET_CHILD_SUBREAPER, 1L, 0L, 0L, 0L) == 0;
}

double process_tree_waited(pid_t session)
{
    struct tree_visit context = {session, getpid(), 0};
    each_process(add_waited, &context);
    return context.waited;
}

bool process_tree_kill(pid_t session)
{
    struct tree_visit context = {session, getpid(), 0};
    if (session > 0) {
        kill(-session, SIGKILL);
    }
    return each_process(kill_member, &context);
}

static void add_time(struct timeval *total, struct timeval more)
{
    total->tv_sec += more.tv_sec;
    total->tv_usec += more.tv_usec;
    if (total->tv_usec >= MICROSECONDS) {
        total->tv_sec += 1;
        total->tv_usec -= MICROSECONDS;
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
    if (reaped > 0 && usage != NULL) {
        add_usage(usage, &one);
    }
    return (pid_t)reaped;
}

static bool ended_within(pid_t session, struct rusage *usage, const sigset_t *child)
{
    struct timespec pause = {0, ROUND_NANOSECONDS};
    for (int rounds = 0; rounds < END_ROUNDS;) {
        pid_t reaped = reap_one(WNOHANG, usage);
        if (reaped < 0 && errno != EINTR) {
            return errno == ECHILD;
        }
        if (reaped == 0 && !process_tree_kill(session)) {
            return false;
        }
        if (reaped == 0) {
            rounds++;
            sigtimedwait(child, NULL, &pause);
        }
    }
    return false;
}

bool process_tree_end(pid_t session, struct rusage *usage)
{
    sigset_t child;
    sigset_t before;
    sigemptyset(&child);
    sigaddset(&child, SIGCHLD);
    sigprocmask(SIG_BLOCK, &child, &before);
    if (session > 0) {
        kill(-session, SIGKILL);
    }
    bool ended = ended_within(session, usage, &child);
    sigprocmask(SIG_SETMASK, &before, NULL);
    return ended;
}
