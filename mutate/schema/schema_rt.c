/* Runtime of the schema mutation engine: the active mutant, the reach bitmap and the `main` wrapper.
 *
 * Linked with `-Wl,--wrap=main`, so the C runtime start code calls __wrap_main, which calls the test's own main
 * (__real_main) with the arguments that are not ours:
 *
 *   (none of ours)                                   run the real main once, nothing active
 *   --rigor-mode reach --rigor-reach FILE --rigor-dir DIR
 *                                                    the unmutated run alone, as the first step of `kill` below; the
 *                                                    sites that ran are written to FILE, one index per line (the
 *                                                    bitmap is shared memory, because ctest runs every test in a
 *                                                    forked child)
 *   --rigor-mode kill --rigor-list FILE --rigor-dir DIR
 *                                                    FILE has one "INDEX NAME" per line. First the real main runs
 *                                                    once in a child with no mutant active (`--out DIR/baseline.res`):
 *                                                    it records which sites this test executes and how much CPU and
 *                                                    wall time the unmutated run takes, which fixes the limits of
 *                                                    this invocation (below). Then, per line, in the order of the
 *                                                    file: a mutant whose site the baseline did not execute is not
 *                                                    run (`unreached`); any other is run in a forked child with INDEX
 *                                                    active and `--out DIR/NAME.res`. One line per run is appended to
 *                                                    DIR/status.txt: "NAME RC TIMEDOUT WALL_MS CPU_MS" (the baseline's
 *                                                    NAME is "baseline") or "NAME unreached". RC is the exit status, -1
 *                                                    if the child died of a signal; TIMEDOUT is 0, 1 (CPU limit) or
 *                                                    2 (wall-clock backstop).
 *
 * Limits (T142). CPU: clamp(20 x the baseline's CPU time, 0.5 s, 180 s), summed over every process of the mutant.
 * Wall-clock backstop, for a mutant that sleeps: clamp(max(20 x the baseline's wall time, 4 x the CPU limit), 30 s,
 * 180 s). A baseline that itself ran into its limit (180 s of either) gives both their maximum. At a limit, and after
 * every run that ended by itself, every descendant is killed and reaped (schema_tree.c), whatever process group or
 * session it is in: no process of one mutant runs beside the next, none outlives this process.
 *
 * The ctest resource limits (RLIMIT_FSIZE, RLIMIT_CPU, RLIMIT_NOFILE, scratch quota) are set by the real main in each
 * child. No allocation: static buffers, and one anonymous shared mapping for the reach bitmap.
 */
#define _GNU_SOURCE
#include "schema_rt.h"
#include "schema_tree.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int __real_main(int argc, char **argv);
int __wrap_main(int argc, char **argv);

enum {
    ARGS_MAX = 32,
    PATH_MAX_LEN = 4096,
    LIST_CAP = 1 << 22,
    LINE_CAP = 256,
    LIMIT_FACTOR = 20,       /* a mutant may use this many times the baseline's time */
    CPU_MIN_MS = 500,
    CPU_MAX_MS = 180000,
    WALL_PER_CPU = 4,        /* the backstop is at least this many times the CPU limit ... */
    WALL_MIN_MS = 30000,     /* ... and never below this: only a mutant that sleeps gets here */
    WALL_MAX_MS = 180000,    /* the most a whole test binary may run (v1's RUN_TIMEOUT_SECONDS) */
    CHECK_MIN_MS = 5,        /* the CPU time of a running mutant is read at most this often */
    TIMED_OUT_CPU = 1,
    TIMED_OUT_WALL = 2,
    EXIT_RT = 2
};

typedef struct {
    const char *mode;
    const char *reach;
    const char *list;
    const char *dir;
} rt_opts_t;

static unsigned char g_idle_map[RIGOR_SCHEMA_MAX]; /* where hits go when nobody reads them */
static char g_list[LIST_CAP];
static char g_res[PATH_MAX_LEN];  /* path buffers are static: the sealed frame limit is 512 bytes */
static char g_st[PATH_MAX_LEN];
static char g_line[LINE_CAP];
static char *g_rest[ARGS_MAX + 3];
static int g_nrest;

unsigned char *rigor_reach = g_idle_map;
int rigor_active = 0;

static int take_option(char **argv, int argc, int *i, rt_opts_t *o) {
    const char **slot = NULL;
    if (strcmp(argv[*i], "--rigor-mode") == 0) {
        slot = &o->mode;
    } else if (strcmp(argv[*i], "--rigor-reach") == 0) {
        slot = &o->reach;
    } else if (strcmp(argv[*i], "--rigor-list") == 0) {
        slot = &o->list;
    } else if (strcmp(argv[*i], "--rigor-dir") == 0) {
        slot = &o->dir;
    } else {
        return 0;
    }
    if (*i + 1 >= argc || *slot != NULL) {
        return -1;
    }
    *slot = argv[*i + 1];
    *i += 1;
    return 1;
}

static int split_args(int argc, char **argv, rt_opts_t *o) {
    g_nrest = 0;
    g_rest[g_nrest++] = argv[0];
    for (int i = 1; i < argc; i++) {
        int taken = take_option(argv, argc, &i, o);
        if (taken < 0) {
            return -1;
        }
        if (taken == 0) {
            if (g_nrest >= ARGS_MAX) {
                return -1;
            }
            g_rest[g_nrest++] = argv[i];
        }
    }
    g_rest[g_nrest] = NULL;
    return 0;
}

static long now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return -1;
    }
    return (long)ts.tv_sec * 1000L + (long)(ts.tv_nsec / 1000000L);
}

/* CPU ms of every child this process has reaped so far, their own reaped children included. */
static long reaped_cpu_ms(void) {
    struct rusage ru;
    if (getrusage(RUSAGE_CHILDREN, &ru) != 0) {
        return -1;
    }
    return (long)(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000L +
           (long)((ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000L);
}

static long clamp(long v, long lo, long hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int write_reach(const char *path, const unsigned char *map) {
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        return -1;
    }
    int bad = 0;
    for (int i = 1; i < RIGOR_SCHEMA_MAX; i++) {
        if (map[i] != 0 && fprintf(f, "%d\n", i) < 0) {
            bad = 1;
        }
    }
    if (fclose(f) != 0) {
        bad = 1;
    }
    return bad ? -1 : 0;
}

static int out_path(char *buf, size_t cap, const char *dir, const char *name, const char *ext) {
    int n = snprintf(buf, cap, "%s/%s.%s", dir, name, ext);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

/* The child: activate the mutant and become the test run. Never returns. */
_Noreturn static void child_run(int index, char *res) {
    char *args[ARGS_MAX + 3];
    int n = 0;
    for (int i = 0; i < g_nrest; i++) {
        args[n++] = g_rest[i];
    }
    args[n++] = (char *)"--out";
    args[n++] = res;
    args[n] = NULL;
    if (rigor_tree_child() != 0 || setpgid(0, 0) != 0) {
        _exit(EXIT_RT);
    }
    rigor_active = index;
    exit(__real_main(n, args));
}

typedef struct {
    long cpu_ms;  /* CPU limit of the whole process tree */
    long wall_ms; /* wall-clock backstop */
} limits_t;

typedef struct {
    int rc;        /* exit status, -1 when the child died of a signal or was killed at a limit */
    int timed_out; /* 0, TIMED_OUT_CPU or TIMED_OUT_WALL */
    long wall_ms;
    long cpu_ms;
} run_t;

/* Waits for pid under the limits. 0: reaped by itself (status set); 1: a limit was reached (out->timed_out says which,
 * the tree is still alive); -1: error. The CPU time of the tree is read when half of what is left of the limit has
 * passed on the wall clock (a single-threaded mutant cannot have used it up before), so a run that ends by itself in
 * less than half the limit never costs a look at /proc. */
static int wait_limits(pid_t pid, const limits_t *lim, int *status, run_t *out) {
    long start = now_ms();
    long check_at = lim->cpu_ms / 2;
    for (;;) {
        long elapsed;
        long used = 0;
        pid_t r = waitpid(pid, status, WNOHANG);
        if (r == pid) {
            return 0;
        }
        if ((r < 0 && errno != EINTR) || start < 0) {
            return -1;
        }
        elapsed = now_ms() - start;
        if (elapsed >= lim->wall_ms) {
            out->timed_out = TIMED_OUT_WALL;
            return 1;
        }
        if (elapsed >= check_at) {
            if (rigor_tree_cpu_ms(&used) != 0) {
                return -1;
            }
            if (used >= lim->cpu_ms) {
                out->timed_out = TIMED_OUT_CPU;
                return 1;
            }
            check_at = elapsed + clamp((lim->cpu_ms - used) / 2, CHECK_MIN_MS, lim->cpu_ms);
        }
        rigor_tree_nap(clamp(check_at, 0, lim->wall_ms) - elapsed);
    }
}

/* One run of the real main with mutant `index` active (0: none). No descendant is left when it returns 0. */
static int run_one(int index, char *res, const limits_t *lim, run_t *out) {
    int status = 0;
    int waited;
    long start = now_ms();
    long cpu0 = reaped_cpu_ms();
    pid_t pid = fork();
    if (pid < 0 || cpu0 < 0) {
        return -1;
    }
    if (pid == 0) {
        child_run(index, res);
    }
    out->timed_out = 0;
    waited = wait_limits(pid, lim, &status, out);
    if (rigor_tree_reap() != 0 || waited < 0) { /* always: also the orphans of a run that ended by itself */
        return -1;
    }
    out->rc = (waited == 0 && WIFEXITED(status)) ? WEXITSTATUS(status) : -1;
    out->wall_ms = now_ms() - start;
    out->cpu_ms = reaped_cpu_ms() - cpu0;
    return 0;
}

static int append_status(const char *dir, const char *line) {
    size_t len = strlen(line);
    int fd;
    ssize_t n;
    if (out_path(g_st, sizeof g_st, dir, "status", "txt") != 0) {
        return -1;
    }
    fd = open(g_st, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600); /* closed again before the next fork */
    if (fd < 0) {
        return -1;
    }
    n = write(fd, line, len);
    return (close(fd) != 0 || n != (ssize_t)len) ? -1 : 0;
}

static int status_run(const char *dir, const char *name, const run_t *run) {
    int n = snprintf(g_line, sizeof g_line, "%s %d %d %ld %ld\n", name, run->rc, run->timed_out, run->wall_ms,
                     run->cpu_ms);
    return (n < 0 || (size_t)n >= sizeof g_line) ? -1 : append_status(dir, g_line);
}

/* The unmutated run of this invocation: its reach goes to `map`, its times fix `lim`. */
static int baseline(const char *dir, unsigned char *map, limits_t *lim) {
    const limits_t most = {CPU_MAX_MS, WALL_MAX_MS};
    run_t run = {0, 0, 0, 0};
    rigor_reach = map;
    if (out_path(g_res, sizeof g_res, dir, "baseline", "res") != 0 || run_one(0, g_res, &most, &run) != 0) {
        return -1;
    }
    rigor_reach = g_idle_map; /* the mutant runs must not add to what the baseline reached */
    *lim = most;
    if (!run.timed_out) {
        lim->cpu_ms = clamp(LIMIT_FACTOR * run.cpu_ms, CPU_MIN_MS, CPU_MAX_MS);
        lim->wall_ms = LIMIT_FACTOR * run.wall_ms;
        if (lim->wall_ms < WALL_PER_CPU * lim->cpu_ms) {
            lim->wall_ms = WALL_PER_CPU * lim->cpu_ms;
        }
        lim->wall_ms = clamp(lim->wall_ms, WALL_MIN_MS, WALL_MAX_MS);
    }
    return status_run(dir, "baseline", &run);
}

static int load_list(const char *path, size_t *len) {
    FILE *f = fopen(path, "r");
    size_t n;
    if (f == NULL) {
        return -1;
    }
    n = fread(g_list, 1, sizeof g_list - 1, f);
    if (ferror(f) != 0 || !feof(f)) {
        (void)fclose(f);
        return -1; /* unreadable or too long */
    }
    if (fclose(f) != 0) {
        return -1;
    }
    g_list[n] = '\0';
    *len = n;
    return 0;
}

static int valid_name(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n > 64) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'z') || s[i] == '_')) {
            return 0;
        }
    }
    return 1;
}

/* Runs the mutant of one list line "INDEX NAME", or says that the baseline did not reach it. */
static int kill_line(char *line, const char *dir, const unsigned char *map, const limits_t *lim) {
    char *end = NULL;
    char *name;
    long index = strtol(line, &end, 10);
    run_t run = {0, 0, 0, 0};
    if (end == line || *end != ' ' || index < 1 || index >= RIGOR_SCHEMA_MAX) {
        return -1;
    }
    name = end + 1;
    if (!valid_name(name) || strcmp(name, "baseline") == 0 || strcmp(name, "status") == 0) {
        return -1;
    }
    if (map[index] == 0) {
        int n = snprintf(g_line, sizeof g_line, "%s unreached\n", name);
        return (n < 0 || (size_t)n >= sizeof g_line) ? -1 : append_status(dir, g_line);
    }
    if (out_path(g_res, sizeof g_res, dir, name, "res") != 0 || run_one((int)index, g_res, lim, &run) != 0) {
        return -1;
    }
    return status_run(dir, name, &run);
}

static int kill_lines(const char *dir, const unsigned char *map, const limits_t *lim) {
    char *line = g_list;
    while (*line != '\0') {
        char *nl = strchr(line, '\n');
        if (nl != NULL) {
            *nl = '\0';
        }
        if (*line != '\0' && kill_line(line, dir, map, lim) != 0) {
            return -1;
        }
        if (nl == NULL) {
            break;
        }
        line = nl + 1;
    }
    return 0;
}

/* Both modes: the baseline in a child; then the reach file (`reach`) or the mutants of the list (`kill`). */
static int run_mode(const rt_opts_t *o, int kill_mode) {
    limits_t lim = {0, 0};
    size_t len = 0;
    void *map;
    int bad;
    if (o->dir == NULL || (kill_mode ? o->list : o->reach) == NULL || rigor_tree_init() != 0) {
        return EXIT_RT;
    }
    if (kill_mode && load_list(o->list, &len) != 0) {
        return EXIT_RT;
    }
    map = mmap(NULL, RIGOR_SCHEMA_MAX, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED) {
        return EXIT_RT;
    }
    bad = baseline(o->dir, (unsigned char *)map, &lim) != 0;
    if (!bad && kill_mode) {
        bad = kill_lines(o->dir, (const unsigned char *)map, &lim) != 0;
    } else if (!bad) {
        bad = write_reach(o->reach, (const unsigned char *)map) != 0;
    }
    if (rigor_tree_reap() != 0 || bad) { /* an error above must not leave a process behind either */
        return EXIT_RT;
    }
    return 0;
}

int __wrap_main(int argc, char **argv) {
    rt_opts_t o = {NULL, NULL, NULL, NULL};
    if (split_args(argc, argv, &o) != 0) {
        return EXIT_RT;
    }
    if (o.mode == NULL) {
        return __real_main(g_nrest, g_rest);
    }
    if (strcmp(o.mode, "reach") == 0) {
        return run_mode(&o, 0);
    }
    return strcmp(o.mode, "kill") == 0 ? run_mode(&o, 1) : EXIT_RT;
}
