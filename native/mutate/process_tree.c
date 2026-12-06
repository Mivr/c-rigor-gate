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
#include <sys/wait.h>
#include <unistd.h>

enum { LINE_BYTES = 256, PATH_BYTES = 64 };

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

static void each_process(void (*visit)(const struct process_entry *, struct tree_visit *), struct tree_visit *context)
{
    DIR *stream = opendir("/proc");
    if (stream == NULL) {
        return;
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
    bool member = entry->session == context->session || entry->parent == context->self;
    if (member && entry->process != context->self) {
        kill(entry->process, SIGKILL);
    }
}

void process_tree_adopt(void)
{
    prctl(PR_SET_CHILD_SUBREAPER, 1L, 0L, 0L, 0L);
}

double process_tree_waited(pid_t session)
{
    struct tree_visit context = {session, getpid(), 0};
    each_process(add_waited, &context);
    return context.waited;
}

void process_tree_kill(pid_t session)
{
    struct tree_visit context = {session, getpid(), 0};
    kill(-session, SIGKILL);
    each_process(kill_member, &context);
}

void process_tree_end(pid_t session)
{
    for (;;) {
        pid_t reaped = waitpid(-1, NULL, WNOHANG);
        if (reaped < 0 && errno != EINTR) {
            return;
        }
        if (reaped == 0) {
            process_tree_kill(session);
            waitpid(-1, NULL, 0);
        }
    }
}
