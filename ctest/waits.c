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

enum { PATH_CAP = 64, TEXT_CAP = 1024, STAT_PARENT_FIELD = 4, STAT_TIME_FIELD = 14, STAT_FIELDS = 17 };
enum { PROC_CAP = 1 << 16, SLOT_CAP = 2 * PROC_CAP };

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

/* One walk of /proc: each process's id, parent id and processor time (its own and that of the children it reaped, in
 * ticks), and whether it descends from the root. A slot table finds a process by its id. */
static pid_t g_pids[PROC_CAP];
static pid_t g_parents[PROC_CAP];
static long long g_ticks[PROC_CAP];
static signed char g_descends[PROC_CAP];
static int32_t g_walk[PROC_CAP];
static int32_t g_slots[SLOT_CAP];
static int32_t g_count;
static int32_t g_seen;

enum { DESCENDS_UNKNOWN = -1, DESCENDS_NO = 0, DESCENDS_YES = 1, DESCENDS_ON_WALK = 2 };

/* The slot of pid: the one that holds it, or the empty one where it goes. */
static int32_t slot_of(pid_t pid) {
    int32_t slot = (int32_t)((uint32_t)pid % SLOT_CAP);
    while (g_slots[slot] != 0 && g_pids[g_slots[slot] - 1] != pid) {
        slot = (slot + 1) % SLOT_CAP;
    }
    return slot;
}

/* The index of pid in this walk, or -1. */
static int32_t index_of(pid_t pid) {
    int32_t slot = slot_of(pid);
    return g_slots[slot] - 1;
}

/* Adds the process named by a /proc entry; 0 = added or gone, 1 = the table is full. */
static int add_process(const char *name) {
    static long long fields[STAT_FIELDS + 1];
    long long ticks = 0;
    if (stat_fields(name, fields) != 0) {
        return 0;
    }
    if (g_count == PROC_CAP) {
        return 1;
    }
    for (int i = STAT_TIME_FIELD; i <= STAT_FIELDS; i++) {
        ticks += fields[i];
    }
    g_pids[g_count] = (pid_t)strtol(name, NULL, 10);
    g_parents[g_count] = (pid_t)fields[STAT_PARENT_FIELD];
    g_ticks[g_count] = ticks;
    g_descends[g_count] = DESCENDS_UNKNOWN;
    g_slots[slot_of(g_pids[g_count])] = g_count + 1;
    g_count++;
    return 0;
}

/* Reads every process in /proc, and counts them in g_seen. 0 = read, 1 = more than PROC_CAP (the table holds the first
 * ones), -1 = /proc cannot be read. */
static int read_processes(void) {
    struct dirent *entry;
    int status = 0;
    DIR *proc = opendir("/proc");
    if (proc == NULL) {
        return -1;
    }
    memset(g_slots, 0, sizeof g_slots);
    g_count = 0;
    g_seen = 0;
    while ((entry = readdir(proc)) != NULL) {
        if (numeric(entry->d_name)) {
            g_seen++;
            status = status == 0 ? add_process(entry->d_name) : status;
        }
    }
    (void)closedir(proc);
    return status;
}

/* The answer at the end of a walk up from one process: known, the root reached, or the chain ended or looped. */
static signed char walk_answer(int32_t at, pid_t root, int32_t *next) {
    pid_t parent;
    if (g_descends[at] == DESCENDS_ON_WALK) {
        return DESCENDS_NO;
    }
    if (g_descends[at] != DESCENDS_UNKNOWN) {
        return g_descends[at];
    }
    parent = g_parents[at];
    if (parent == root) {
        return DESCENDS_YES;
    }
    *next = parent > 1 ? index_of(parent) : -1;
    return *next < 0 ? DESCENDS_NO : DESCENDS_UNKNOWN;
}

/* 1 when root is an ancestor of process i, at any depth. Every process on the walk keeps the answer, so one walk of
 * /proc costs time in proportion to the number of processes. */
static int descends(int32_t i, pid_t root) {
    int32_t length = 0, at = i, next = -1;
    signed char answer;
    while ((answer = walk_answer(at, root, &next)) == DESCENDS_UNKNOWN) {
        g_descends[at] = DESCENDS_ON_WALK;
        g_walk[length++] = at;
        at = next;
    }
    if (g_descends[at] == DESCENDS_UNKNOWN) {
        g_descends[at] = answer;
    }
    while (length > 0) {
        g_descends[g_walk[--length]] = answer;
    }
    return answer == DESCENDS_YES;
}

/* 1 when root is an ancestor of the process named by a /proc entry, by reading its parents one by one. A chain longer
 * than the number of processes in /proc is a loop. Only for a /proc too large for the table: it costs a read per parent. */
static int descends_by_reads(const char *name, pid_t root) {
    static long long fields[STAT_FIELDS + 1];
    static char at[PATH_CAP];
    long pid = strtol(name, NULL, 10);
    for (int32_t step = 0; step <= g_seen && pid > 1; step++) {
        (void)snprintf(at, sizeof at, "%ld", pid);
        if (stat_fields(at, fields) != 0) {
            return 0;
        }
        pid = (long)fields[STAT_PARENT_FIELD];
        if (pid == (long)root) {
            return 1;
        }
    }
    return 0;
}

/* The processor time (ticks) and the longest wait of one process that descends from root, added to the totals. */
static void add_usage(const char *name, long long *cpu_ticks, int64_t *waited_ms) {
    static long long fields[STAT_FIELDS + 1];
    int64_t waited;
    if (stat_fields(name, fields) != 0) {
        return;
    }
    for (int i = STAT_TIME_FIELD; i <= STAT_FIELDS; i++) {
        *cpu_ticks += fields[i];
    }
    waited = ctest_waited_ms((pid_t)strtol(name, NULL, 10));
    *waited_ms = waited > *waited_ms ? waited : *waited_ms;
}

/* ctest_tree_usage for a /proc too large for the table: the same totals, from reads of each process's parents. */
static int usage_by_reads(pid_t root, long long *cpu_ticks, int64_t *waited_ms) {
    struct dirent *entry;
    DIR *proc = opendir("/proc");
    if (proc == NULL) {
        return -1;
    }
    while ((entry = readdir(proc)) != NULL) {
        if (numeric(entry->d_name) && descends_by_reads(entry->d_name, root)) {
            add_usage(entry->d_name, cpu_ticks, waited_ms);
        }
    }
    (void)closedir(proc);
    return 0;
}

int ctest_tree_usage(pid_t root, int64_t *waited_ms, int64_t *cpu_ms) {
    long ticks = sysconf(_SC_CLK_TCK);
    long long cpu_ticks = 0;
    int status = ticks <= 0 ? -1 : read_processes();
    *waited_ms = 0;
    if (status < 0 || (status > 0 && usage_by_reads(root, &cpu_ticks, waited_ms) != 0)) {
        return -1;
    }
    for (int32_t i = 0; status == 0 && i < g_count; i++) {
        int64_t waited;
        if (!descends(i, root)) {
            continue;
        }
        cpu_ticks += g_ticks[i];
        waited = ctest_waited_ms(g_pids[i]);
        *waited_ms = waited > *waited_ms ? waited : *waited_ms;
    }
    *cpu_ms = (int64_t)(cpu_ticks * 1000 / ticks);
    return 0;
}

/* ctest_tree_kill for a /proc too large for the table: how many it found, or -1. */
static int kill_by_reads(pid_t root) {
    int found = 0;
    struct dirent *entry;
    DIR *proc = opendir("/proc");
    if (proc == NULL) {
        return -1;
    }
    while ((entry = readdir(proc)) != NULL) {
        if (numeric(entry->d_name) && descends_by_reads(entry->d_name, root)) {
            (void)kill((pid_t)strtol(entry->d_name, NULL, 10), SIGKILL);
            found++;
        }
    }
    (void)closedir(proc);
    return found;
}

int ctest_tree_kill(pid_t root) {
    int found = 0;
    int status = read_processes();
    if (status != 0) {
        return status < 0 ? -1 : kill_by_reads(root);
    }
    for (int32_t i = 0; i < g_count; i++) {
        if (descends(i, root)) {
            (void)kill(g_pids[i], SIGKILL);
            found++;
        }
    }
    return found;
}
