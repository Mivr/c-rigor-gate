/* See waits.h. Static buffers: the runner's functions keep small stack frames. */
#define _GNU_SOURCE
#include "waits.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { PATH_CAP = 64, TEXT_CAP = 1024, STAT_PARENT_FIELD = 4, STAT_TIME_FIELD = 14, STAT_FIELDS = 17, TREE_DEPTH_CAP = 64 };

static char g_path[PATH_CAP];
static char g_text[TEXT_CAP];

/* Reads the file into g_text, NUL-terminated. Its length, or -1. */
static ssize_t read_text(const char *path) {
    ssize_t n;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    n = read(fd, g_text, sizeof g_text - 1);
    (void)close(fd);
    if (n < 0) {
        return -1;
    }
    g_text[n] = '\0';
    return n;
}

/* The run_delay of one schedstat file, in ns; -1 when absent or malformed. */
static int64_t run_delay_ns(const char *path) {
    char *end = NULL;
    unsigned long long delay;
    char *space;
    if (read_text(path) <= 0) {
        return -1;
    }
    space = strchr(g_text, ' ');
    if (space == NULL) {
        return -1;
    }
    errno = 0;
    delay = strtoull(space + 1, &end, 10);
    if (errno != 0 || end == space + 1) {
        return -1;
    }
    return (int64_t)delay;
}

static int numeric(const char *name) {
    if (name[0] == '\0') {
        return 0;
    }
    for (const char *p = name; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            return 0;
        }
    }
    return 1;
}

int ctest_waits_available(void) {
    return run_delay_ns("/proc/self/schedstat") >= 0;
}

int64_t ctest_waited_ms(pid_t pid) {
    int64_t longest = -1;
    struct dirent *entry;
    DIR *tasks;
    (void)snprintf(g_path, sizeof g_path, "/proc/%ld/task", (long)pid);
    tasks = opendir(g_path);
    if (tasks == NULL) {
        return -1;
    }
    while ((entry = readdir(tasks)) != NULL) {
        int64_t delay;
        if (!numeric(entry->d_name)) {
            continue;
        }
        (void)snprintf(g_path, sizeof g_path, "/proc/%ld/task/%s/schedstat", (long)pid, entry->d_name);
        delay = run_delay_ns(g_path);
        longest = delay / 1000000 > longest ? delay / 1000000 : longest;
    }
    (void)closedir(tasks);
    return longest;
}

/* Fields 3.. of /proc/<pid>/stat (after the command name) into fields[3..]; 0 = read. */
static int stat_fields(const char *name, long long *fields) {
    char *p;
    (void)snprintf(g_path, sizeof g_path, "/proc/%s/stat", name);
    if (read_text(g_path) <= 0 || (p = strrchr(g_text, ')')) == NULL) {
        return -1;
    }
    p++;
    for (int i = 3; i <= STAT_FIELDS; i++) {
        while (*p == ' ') {
            p++;
        }
        fields[i] = i == 3 ? (long long)*p : strtoll(p, NULL, 10);
        while (*p != ' ' && *p != '\0') {
            p++;
        }
    }
    return 0;
}

/* 1 when root is an ancestor of pid, by the parent ids of /proc/<pid>/stat. */
static int descends_from(long pid, pid_t root) {
    static long long fields[STAT_FIELDS + 1];
    static char name[PATH_CAP];
    for (int depth = 0; depth < TREE_DEPTH_CAP && pid > 1; depth++) {
        (void)snprintf(name, sizeof name, "%ld", pid);
        if (stat_fields(name, fields) != 0) {
            return 0;
        }
        pid = (long)fields[STAT_PARENT_FIELD];
        if (pid == (long)root) {
            return 1;
        }
    }
    return 0;
}

int ctest_tree_usage(pid_t root, int64_t *waited_ms, int64_t *cpu_ms) {
    static long long fields[STAT_FIELDS + 1];
    long ticks = sysconf(_SC_CLK_TCK);
    long long cpu_ticks = 0;
    struct dirent *entry;
    DIR *proc = opendir("/proc");
    if (proc == NULL || ticks <= 0) {
        if (proc != NULL) {
            (void)closedir(proc);
        }
        return -1;
    }
    *waited_ms = 0;
    while ((entry = readdir(proc)) != NULL) {
        long pid;
        int64_t waited;
        if (!numeric(entry->d_name) || !descends_from(pid = strtol(entry->d_name, NULL, 10), root) ||
            stat_fields(entry->d_name, fields) != 0) {
            continue;
        }
        for (int i = STAT_TIME_FIELD; i <= STAT_FIELDS; i++) {
            cpu_ticks += fields[i];
        }
        waited = ctest_waited_ms((pid_t)pid);
        *waited_ms = waited > *waited_ms ? waited : *waited_ms;
    }
    (void)closedir(proc);
    *cpu_ms = (int64_t)(cpu_ticks * 1000 / ticks);
    return 0;
}

int ctest_tree_kill(pid_t root) {
    int found = 0;
    struct dirent *entry;
    DIR *proc = opendir("/proc");
    if (proc == NULL) {
        return -1;
    }
    while ((entry = readdir(proc)) != NULL) {
        long pid;
        if (numeric(entry->d_name) && descends_from(pid = strtol(entry->d_name, NULL, 10), root)) {
            (void)kill((pid_t)pid, SIGKILL);
            found++;
        }
    }
    (void)closedir(proc);
    return found;
}
