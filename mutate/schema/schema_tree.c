/* The process tree of a mutant run: CPU time, kill and reap of every descendant (T142). See schema_tree.h. */
#define _GNU_SOURCE
#include "schema_tree.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum {
    PROC_MAX = 16384,  /* processes /proc may list; more is an error, never a partial tree */
    STAT_CAP = 1024,
    REAP_ROUNDS = 3000, /* kill-and-wait rounds before giving up (about 30 s) */
    STAT_PPID = 2,      /* fields of /proc/PID/stat counted from the one after the command: state is 1 */
    STAT_UTIME = 12,
    STAT_CSTIME = 15
};

typedef struct {
    pid_t pid;
    pid_t ppid;
    long ticks; /* utime + stime + cutime + cstime */
    int in;     /* a descendant of this process */
} proc_t;

static proc_t g_procs[PROC_MAX];
static int g_nprocs;
static char g_stat[STAT_CAP];
static sigset_t g_old_mask;
static sigset_t g_chld;
static long g_tick_hz;

/* Parses the text of a /proc/PID/stat after the command name, which may itself hold spaces and brackets. */
static int parse_stat(char *text, proc_t *p) {
    char *at = strrchr(text, ')');
    long field[STAT_CSTIME + 1];
    if (at == NULL) {
        return -1;
    }
    at += 1;
    for (int i = 1; i <= STAT_CSTIME; i++) {
        char *end = NULL;
        while (*at == ' ') {
            at += 1;
        }
        if (i == 1) { /* the state letter */
            if (*at == '\0') {
                return -1;
            }
            at += 1;
            continue;
        }
        errno = 0;
        field[i] = strtol(at, &end, 10);
        if (end == at || errno != 0) {
            return -1;
        }
        at = end;
    }
    p->ppid = (pid_t)field[STAT_PPID];
    p->ticks = 0;
    for (int i = STAT_UTIME; i <= STAT_CSTIME; i++) {
        p->ticks += field[i];
    }
    return 0;
}

/* 0 = filled in, 1 = the process is gone, -1 = /proc cannot be read. */
static int read_stat(const char *name, proc_t *p) {
    char path[64];
    ssize_t n;
    int fd;
    int len = snprintf(path, sizeof path, "/proc/%s/stat", name);
    if (len < 0 || (size_t)len >= sizeof path) {
        return -1;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return (errno == ENOENT || errno == ESRCH) ? 1 : -1;
    }
    n = read(fd, g_stat, sizeof g_stat - 1);
    if (close(fd) != 0 && n >= 0) {
        return -1;
    }
    if (n <= 0) {
        return (n == 0 || errno == ESRCH) ? 1 : -1;
    }
    g_stat[n] = '\0';
    return parse_stat(g_stat, p);
}

static int all_digits(const char *s) {
    if (*s == '\0') {
        return 0;
    }
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9') {
            return 0;
        }
    }
    return 1;
}

/* Marks every process whose parent chain reaches `self`. */
static void mark_descendants(pid_t self) {
    int changed = 1;
    while (changed) {
        changed = 0;
        for (int i = 0; i < g_nprocs; i++) {
            int found = g_procs[i].ppid == self;
            if (g_procs[i].in) {
                continue;
            }
            for (int j = 0; j < g_nprocs && !found; j++) {
                found = g_procs[j].in && g_procs[j].pid == g_procs[i].ppid;
            }
            if (found) {
                g_procs[i].in = 1;
                changed = 1;
            }
        }
    }
}

/* Reads /proc into g_procs and marks the descendants of this process. */
static int scan(void) {
    DIR *dir = opendir("/proc");
    struct dirent *e;
    int bad = 0;
    if (dir == NULL) {
        return -1;
    }
    g_nprocs = 0;
    while (!bad && (e = readdir(dir)) != NULL) {
        proc_t p = {0, 0, 0, 0};
        int r;
        if (!all_digits(e->d_name)) {
            continue;
        }
        r = read_stat(e->d_name, &p);
        if (r == 1) {
            continue;
        }
        if (r != 0 || g_nprocs >= PROC_MAX) {
            bad = 1;
            break;
        }
        p.pid = (pid_t)strtol(e->d_name, NULL, 10);
        g_procs[g_nprocs++] = p;
    }
    if (closedir(dir) != 0 || bad) {
        return -1;
    }
    mark_descendants(getpid());
    return 0;
}

int rigor_tree_init(void) {
    proc_t self = {0, 0, 0, 0};
    g_tick_hz = sysconf(_SC_CLK_TCK);
    if (g_tick_hz <= 0 || prctl(PR_SET_CHILD_SUBREAPER, 1L, 0L, 0L, 0L) != 0) {
        return -1;
    }
    if (sigemptyset(&g_chld) != 0 || sigaddset(&g_chld, SIGCHLD) != 0 ||
        sigprocmask(SIG_BLOCK, &g_chld, &g_old_mask) != 0) {
        return -1;
    }
    /* /proc must be this pid namespace's: the tree is found by pid. */
    if (read_stat("self", &self) != 0 || self.ppid != getppid()) {
        return -1;
    }
    return 0;
}

int rigor_tree_child(void) {
    return sigprocmask(SIG_SETMASK, &g_old_mask, NULL);
}

int rigor_tree_cpu_ms(long *ms) {
    long ticks = 0;
    if (scan() != 0) {
        return -1;
    }
    for (int i = 0; i < g_nprocs; i++) {
        if (g_procs[i].in) {
            ticks += g_procs[i].ticks;
        }
    }
    *ms = ticks * 1000L / g_tick_hz;
    return 0;
}

void rigor_tree_nap(long ms) {
    struct timespec ts;
    if (ms <= 0) {
        return;
    }
    ts.tv_sec = ms / 1000L;
    ts.tv_nsec = (ms % 1000L) * 1000000L;
    (void)sigtimedwait(&g_chld, NULL, &ts); /* a timeout or an interruption only makes the caller look again */
}

static int kill_descendants(void) {
    if (scan() != 0) {
        return -1;
    }
    for (int i = 0; i < g_nprocs; i++) {
        if (g_procs[i].in && kill(g_procs[i].pid, SIGKILL) != 0 && errno != ESRCH) {
            return -1;
        }
    }
    return 0;
}

int rigor_tree_reap(void) {
    for (int round = 0; round < REAP_ROUNDS; round++) {
        int status = 0;
        pid_t r;
        do {
            r = waitpid(-1, &status, WNOHANG);
        } while (r > 0 || (r < 0 && errno == EINTR));
        if (r < 0) {
            return errno == ECHILD ? 0 : -1; /* ECHILD: no child, so no descendant (orphans become children) */
        }
        if (kill_descendants() != 0) {
            return -1;
        }
        rigor_tree_nap(round < 20 ? 1 : 10);
    }
    return -1;
}
