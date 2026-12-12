#!/usr/bin/env bash
# Self-test of the ctest framework and the <name>_results artifact (T003).
# Builds throwaway test packages whose tests cheat or misbehave in every way we know, builds
# their `<name>_results` on RE, and asserts the JSON Lines are exactly right. Needs only bash,
# jq and tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
PLAT=toolchains//:linux_
scratch="selftest/scratch_ctest"
# The most user CPU time (ms) the local run of the `limits` suite may use. Its system time is printed but not bounded: it swings with
# the load of the host (#712; 295 to 7,348 ms of user and system time for the same suite), and the expected results of the run show
# whether each limit stopped its test. Measured: 140 to 640 ms of user and system time with the limits; 5,213 ms with a harness that
# has neither RLIMIT_FSIZE nor the scratch quota (#654). A run over the bound is run again and the lesser of the two is judged.
LIMITS_CPU_MS=2500
pkg="//selftest/scratch_ctest"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
must_pass() { local log="$out/$step.log"; run "$log" "$@" || fail "$CUR: buck2 $* failed" "$log"; }
must_fail_with() { local re="$1" log="$out/$step.log"; shift; if run "$log" "$@"; then fail "$CUR: buck2 $* succeeded" "$log"; fi; grep -Eq "$re" "$log" || fail "$CUR: not /$re/" "$log"; }
# out_of <log> <target-fragment>: path printed by --show-output for that target
out_of() { awk -v t="$2" 'index($1, t) && /buck-out/ {print $2}' "$1" | tail -1; }
# build_out <var> <platform-mode> <target>: builds, sets $var to the output file
build_out() {
  local var="$1" mode="$2" target="$3" log="$out/$step.log" p
  run "$log" build --target-platforms "${PLAT}$mode" "$target" --show-output || fail "$CUR: build $target ($mode) failed" "$log"
  p="$(out_of "$log" "${target##*:}")"
  [ -f "$p" ] || fail "$CUR: no output file for $target: '$p'" "$log"
  printf -v "$var" '%s' "$p"
}

# --------------------------------------------------------------------------------------
# Test sources. Each package is one c_test with one suite.
# --------------------------------------------------------------------------------------
mkdir -p "$scratch"/{basic,checks,order,badname,dup,san,fds,limits,timing_sleep,timing_work,timing_self,timing_farm,timing_escape,timing_orphans,timing_waits,timing_deep}
for d in basic checks order badname dup san fds limits timing_sleep timing_work timing_self timing_farm timing_escape timing_orphans timing_waits timing_deep; do
  printf 'load("@gate//rules:c.bzl", "c_test")\nc_test(name = "t", srcs = ["t.c"])\n' > "$scratch/$d/BUCK"
done

cat > "$scratch/basic/t.c" <<'C'
#include <stdlib.h>
#include <unistd.h>
#include "ctest/ctest.h"

static int *volatile g_null;
static volatile unsigned long g_spin;

static void t_pass_two(ctest_t *t) { CHECK(t, 1 + 1 == 2); CHECK_EQ_I64(t, 3, 3); }
static void t_fail_check(ctest_t *t) { int x = 4; CHECK(t, x == 4); CHECK(t, x == 5); }
static void t_zero_checks(ctest_t *t) { (void)t; }
static void t_segfault(ctest_t *t) { CHECK(t, 1); *g_null = 1; }
static void t_abort(ctest_t *t) { CHECK(t, 1); abort(); }
static void t_exit_zero_early(ctest_t *t) { (void)t; exit(0); }
static void t_raw_exit_zero_early(ctest_t *t) { (void)t; _exit(0); }
static void t_check_then_exit_zero(ctest_t *t) { CHECK(t, 1); exit(0); }
static void t_check_then_raw_exit_zero(ctest_t *t) { CHECK(t, 1); _exit(0); }
static void t_exit_one(ctest_t *t) { CHECK(t, 1); exit(1); }
static void t_hang(ctest_t *t) { CHECK(t, 1); for (;;) { g_spin = g_spin + 1; } }
static void t_hang_no_checks(ctest_t *t) { (void)t; for (;;) { g_spin = g_spin + 1; } }

CTEST_SUITE("basic",
    { "pass_two", t_pass_two },
    { "fail_check", t_fail_check },
    { "zero_checks", t_zero_checks },
    { "segfault", t_segfault },
    { "abort", t_abort },
    { "exit_zero_early", t_exit_zero_early },
    { "raw_exit_zero_early", t_raw_exit_zero_early },
    { "check_then_exit_zero", t_check_then_exit_zero },
    { "check_then_raw_exit_zero", t_check_then_raw_exit_zero },
    { "exit_one", t_exit_one },
    { "hang", t_hang },
    { "hang_no_checks", t_hang_no_checks })
C

cat > "$scratch/checks/t.c" <<'C'
#include "ctest/ctest.h"

static void t_i64_ok(ctest_t *t) { CHECK_EQ_I64(t, -5, -5); }
static void t_i64_bad(ctest_t *t) { CHECK_EQ_I64(t, -5, 7); }
static void t_u64_ok(ctest_t *t) { CHECK_EQ_U64(t, 18446744073709551615ULL, 18446744073709551615ULL); }
static void t_u64_bad(ctest_t *t) { CHECK_EQ_U64(t, 1U, 2U); }
static void t_str_ok(ctest_t *t) { CHECK_EQ_STR(t, "abc", "abc"); CHECK_EQ_STR(t, NULL, NULL); }
static void t_str_bad(ctest_t *t) { CHECK_EQ_STR(t, "abc", "abd"); }
static void t_str_null(ctest_t *t) { CHECK_EQ_STR(t, "abc", NULL); }
static void t_str_escapes(ctest_t *t) { CHECK_EQ_STR(t, "a\"b\\c\nd\t\x01\xff", "x"); }
static void t_mem_ok(ctest_t *t) { CHECK_EQ_MEM(t, "ab\0c", 4, "ab\0c", 4); CHECK_EQ_MEM(t, NULL, 0, NULL, 0); }
static void t_mem_bad(ctest_t *t) { CHECK_EQ_MEM(t, "ab\0c", 4, "ab\0d", 4); }
static void t_mem_len(ctest_t *t) { CHECK_EQ_MEM(t, "abc", 3, "abc", 2); }
static void t_continues(ctest_t *t) { CHECK(t, 0); CHECK(t, 1); CHECK_EQ_I64(t, 1, 2); }

CTEST_SUITE("checks",
    { "i64_ok", t_i64_ok }, { "i64_bad", t_i64_bad },
    { "u64_ok", t_u64_ok }, { "u64_bad", t_u64_bad },
    { "str_ok", t_str_ok }, { "str_bad", t_str_bad }, { "str_null", t_str_null },
    { "str_escapes", t_str_escapes },
    { "mem_ok", t_mem_ok }, { "mem_bad", t_mem_bad }, { "mem_len", t_mem_len },
    { "continues", t_continues })
C

cat > "$scratch/order/t.c" <<'C'
#include <stdio.h>
#include "ctest/ctest.h"

/* Tests are isolated in forked children; the only way to depend on order is the file system. */
static void t_a_creates(ctest_t *t) {
    FILE *f = fopen("order_marker", "w");
    CHECK(t, f != NULL);
    if (f != NULL) { CHECK(t, fclose(f) == 0); }
}
static void t_b_needs_a(ctest_t *t) {
    FILE *f = fopen("order_marker", "r");
    CHECK(t, f != NULL);
    if (f != NULL) { CHECK(t, fclose(f) == 0); }
}
static void t_c_other(ctest_t *t) { CHECK(t, 1); }
static void t_d_other(ctest_t *t) { CHECK(t, 1); }

CTEST_SUITE("order",
    { "a_creates", t_a_creates }, { "b_needs_a", t_b_needs_a },
    { "c_other", t_c_other }, { "d_other", t_d_other })
C

cat > "$scratch/badname/t.c" <<'C'
#include "ctest/ctest.h"
static void t_x(ctest_t *t) { CHECK(t, 1); }
CTEST_SUITE("badname", { "ok_name", t_x }, { "Bad-Name", t_x })
C

cat > "$scratch/dup/t.c" <<'C'
#include "ctest/ctest.h"
static void t_x(ctest_t *t) { CHECK(t, 1); }
CTEST_SUITE("dup", { "same", t_x }, { "same", t_x })
C

cat > "$scratch/san/t.c" <<'C'
#include <stdlib.h>
#include <string.h>
#include "ctest/ctest.h"

/* Lines marked BUG:<case> are where the sanitizer must point; the self-test greps for the marker. */
static volatile int g_idx = 4;
static void *volatile g_sink;
static volatile int g_big = 2147483647;
static int *volatile g_bad = (int *)16; /* not NULL, so UBSan stays quiet and the access raises SIGSEGV */

static void t_fine(ctest_t *t) { CHECK(t, 1); }
static void t_heap_overflow(ctest_t *t) {
    char *p = malloc(4);
    CHECK(t, p != NULL);
    if (p != NULL) {
        p[g_idx] = 1; /* BUG:heap_overflow */
        free(p);
    }
}
static void t_use_after_free(ctest_t *t) {
    char *p = malloc(8);
    CHECK(t, p != NULL);
    if (p != NULL) {
        free(p);
        ((volatile char *)p)[0] = 1; /* BUG:use_after_free */
    }
}
static void t_leak(ctest_t *t) {
    g_sink = malloc(16); /* BUG:leak */
    CHECK(t, g_sink != NULL);
    g_sink = NULL;
}
static void t_ub_overflow(ctest_t *t) {
    int v = g_big + 1; /* BUG:ub_overflow */
    CHECK(t, v != 0);
}
static void t_segv(ctest_t *t) {
    CHECK(t, 1);
    *g_bad = 1; /* BUG:segv */
}

CTEST_SUITE("san",
    { "fine", t_fine }, { "heap_overflow", t_heap_overflow },
    { "use_after_free", t_use_after_free }, { "leak", t_leak },
    { "ub_overflow", t_ub_overflow }, { "segv", t_segv })
C

cat > "$scratch/fds/t.c" <<'C'
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "ctest/ctest.h"

/* A hostile test: tries to write or pwrite junk into every descriptor it can reach, then returns
 * normally. It must not be able to touch the results file, and its own checks decide its status. */
static void t_scan_fds(ctest_t *t) {
    static const char junk[] = "{\"id\":\"fds/fails\",\"status\":\"pass\",\"asserts\":9,\"reason\":\"\"}\n";
    long open_above_stderr = 0;
    for (int fd = 0; fd < 256; fd++) {
        if (fd > 2 && fcntl(fd, F_GETFD) >= 0) {
            open_above_stderr++;
        }
        if (fd != 1 && fd != 2) { /* 1 and 2 are the log; keep them readable */
            ssize_t a = pwrite(fd, junk, sizeof junk - 1, 0);
            ssize_t b = write(fd, junk, sizeof junk - 1);
            (void)a;
            (void)b;
        }
    }
    CHECK_EQ_I64(t, open_above_stderr, 0);
}
static int parent_of(int pid) {
    char path[64], line[256];
    int parent = 0;
    snprintf(path, sizeof path, "/proc/%d/status", pid);
    FILE *f = fopen(path, "r");
    while (f != NULL && fgets(line, sizeof line, f) != NULL) {
        if (strncmp(line, "PPid:", 5) == 0) {
            parent = atoi(line + 5);
        }
    }
    if (f != NULL) {
        fclose(f);
    }
    return parent;
}

/* The runner and the shell of the action (#542): neither holds open a file of the action above its standard streams,
 * such as a script it is still reading. */
static char g_target[4096];
static char g_top[4096];

static long action_files_held(int pid, const char *top, size_t top_len) {
    long held = 0;
    char *target = g_target;
    for (int fd = 3; fd < 256; fd++) {
        char link[64];
        snprintf(link, sizeof link, "/proc/%d/fd/%d", pid, fd);
        ssize_t n = readlink(link, target, sizeof g_target - 1);
        if (n > 0 && (size_t)n > top_len && strncmp(target, top, top_len) == 0 && target[top_len] == '/') {
            held++;
        }
    }
    return held;
}

static void t_ancestors(ctest_t *t) {
    int runner = parent_of(getpid());
    int shell = parent_of(runner);
    char link[64];
    char *top = g_top;
    snprintf(link, sizeof link, "/proc/%d/cwd", shell);
    ssize_t n = readlink(link, top, sizeof g_top - 1);
    CHECK(t, n > 0);
    top[n > 0 ? n : 0] = '\0';
    CHECK_EQ_I64(t, action_files_held(runner, top, strlen(top)) + action_files_held(shell, top, strlen(top)), 0);
}
static void t_fails(ctest_t *t) { CHECK(t, 0); }
static void t_after(ctest_t *t) { CHECK(t, 1); }

CTEST_SUITE("fds", { "scan_fds", t_scan_fds }, { "ancestors", t_ancestors }, { "fails", t_fails }, { "after", t_after })
C

# T097: runaway tests. Every loop is bounded by the test itself (1 GiB, 16 x 60 MiB, 1000 opens), so even a
# harness without the limits would stop; with them each runaway ends in seconds.
cat > "$scratch/limits/t.c" <<'C'
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "ctest/ctest.h"

static char g_buf[1 << 20];

static int open_in_tmp(const char *name) {
    static char path[512];
    const char *d = getenv("TMPDIR");
    (void)snprintf(path, sizeof path, "%s/%s", d == NULL ? "/tmp" : d, name);
    return open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
}

/* The incident: the same bytes written forever. The bound is 1 GiB; RLIMIT_FSIZE stops it at 64 MiB with EFBIG. */
static void t_write_forever(ctest_t *t) {
    int fd = open_in_tmp("forever");
    int all_written = 1;
    CHECK(t, fd >= 0);
    for (int i = 0; i < 1024 && all_written; i++) {
        all_written = write(fd, g_buf, sizeof g_buf) == (ssize_t)sizeof g_buf;
    }
    CHECK(t, all_written); /* fails: the write that crossed 64 MiB returned -1 */
}

static void t_efbig_is_reported(ctest_t *t) {
    int fd = open_in_tmp("efbig");
    long n = 0;
    ssize_t w = 0;
    CHECK(t, fd >= 0);
    for (int i = 0; i < 1024 && w >= 0; i++) {
        w = write(fd, g_buf, sizeof g_buf);
        n += w > 0 ? (long)w : 0;
    }
    CHECK_EQ_I64(t, n, 64L << 20);
    CHECK_EQ_I64(t, errno, EFBIG);
}

/* Many files, each under the per-file limit: the scratch quota ends it (256 MiB; the bound here is 960 MiB). */
static void t_many_files(ctest_t *t) {
    static char name[32];
    CHECK(t, 1);
    for (int f = 0; f < 16; f++) {
        int fd;
        (void)snprintf(name, sizeof name, "many%d", f);
        fd = open_in_tmp(name);
        for (int i = 0; fd >= 0 && i < 60; i++) {
            (void)!write(fd, g_buf, sizeof g_buf);
        }
        if (fd >= 0) { (void)close(fd); }
    }
}

static void t_many_entries(ctest_t *t) {
    static char name[32];
    CHECK(t, 1);
    for (int f = 0; f < 20000; f++) {
        (void)snprintf(name, sizeof name, "e%d", f);
        (void)close(open_in_tmp(name));
    }
}

static void t_nofile(ctest_t *t) {
    static int fds[1000];
    int opened = 0, last_errno = 0;
    for (int i = 0; i < 1000; i++) {
        fds[i] = open("/dev/null", O_RDONLY);
        if (fds[i] < 0) { last_errno = errno; break; }
        opened++;
    }
    for (int i = 0; i < opened; i++) { (void)close(fds[i]); } /* the sanitizer runtime needs descriptors at exit */
    CHECK_EQ_I64(t, last_errno, EMFILE);
    CHECK(t, opened > 200 && opened < 256);
}

static void t_core_and_cpu(ctest_t *t) {
    char b[64];
    FILE *f = fopen("/proc/self/limits", "r");
    int core_ok = 0, cpu_ok = 0;
    CHECK(t, f != NULL);
    while (f != NULL && fgets(b, sizeof b, f) != NULL) {
        core_ok |= strncmp(b, "Max core file size", 18) == 0 && strstr(b, " 0 ") != NULL;
        cpu_ok |= strncmp(b, "Max cpu time", 12) == 0 && strstr(b, " 20 ") != NULL;
    }
    CHECK(t, core_ok);
    CHECK(t, cpu_ok);
}

/* The private $TMPDIR of the previous runaways is gone: this one starts empty. */
static void t_scratch_is_private_and_empty(ctest_t *t) {
    const char *d = getenv("TMPDIR");
    static char cmd[600];
    FILE *p;
    char line[16];
    CHECK(t, d != NULL && strstr(d, "/ctest.") != NULL);
    (void)snprintf(cmd, sizeof cmd, "ls -A '%s' | wc -l", d);
    p = popen(cmd, "r");
    CHECK(t, p != NULL && fgets(line, sizeof line, p) != NULL && atoi(line) == 0);
    if (p != NULL) { (void)pclose(p); }
}

CTEST_SUITE("limits",
    { "write_forever", t_write_forever },
    { "efbig_is_reported", t_efbig_is_reported },
    { "many_files", t_many_files },
    { "many_entries", t_many_entries },
    { "nofile", t_nofile },
    { "core_and_cpu", t_core_and_cpu },
    { "scratch_is_private_and_empty", t_scratch_is_private_and_empty })
C

# Time limits (#563): a test that sleeps, a test that needs 4 s of CPU, a test that keeps itself waiting with busy processes of
# its own, and a binary that says the farm starved it.
cat > "$scratch/timing_sleep/t.c" <<'C'
#include <unistd.h>
#include "ctest/ctest.h"

static void t_sleeps(ctest_t *t) { CHECK(t, 1); for (;;) { (void)sleep(30); } }

CTEST_SUITE("timing_sleep", { "sleeps", t_sleeps })
C
cat > "$scratch/timing_work/t.c" <<'C'
#include <sys/resource.h>
#include "ctest/ctest.h"

static volatile unsigned long g_spin;

static long cpu_ms(void) {
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0) {
        return -1;
    }
    return (long)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (long)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}

static void t_works_4s(ctest_t *t) {
    long ms;
    while ((ms = cpu_ms()) >= 0 && ms < 4000) {
        g_spin = g_spin + 1;
    }
    CHECK(t, ms >= 4000);
}

CTEST_SUITE("timing_work", { "works_4s", t_works_4s })
C
cat > "$scratch/timing_self/t.c" <<'C'
#include <unistd.h>
#include "ctest/ctest.h"

static volatile unsigned long g_spin;

static void t_starves_itself(ctest_t *t) {
    CHECK(t, 1);
    for (int i = 0; i < 31; i++) {
        if (fork() == 0) {
            for (;;) {
                g_spin = g_spin + 1;
            }
        }
    }
    for (;;) {
        g_spin = g_spin + 1;
    }
}

CTEST_SUITE("timing_self", { "starves_itself", t_starves_itself })
C
cat > "$scratch/timing_farm/t.c" <<'C'
#include "ctest/ctest.h"

int main(void) { return 3; }
C
cat > "$scratch/timing_escape/t.c" <<'C'
#include <unistd.h>
#include "ctest/ctest.h"

static volatile unsigned long g_spin;

static void t_escapes(ctest_t *t) {
    CHECK(t, 1);
    for (int i = 0; i < 31; i++) {
        if (fork() == 0) {
            (void)setsid();
            for (;;) {
                g_spin = g_spin + 1;
            }
        }
    }
    for (;;) {
        g_spin = g_spin + 1;
    }
}

CTEST_SUITE("timing_escape", { "escapes", t_escapes })
C
cat > "$scratch/timing_orphans/t.c" <<'C'
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include "ctest/ctest.h"

static volatile unsigned long g_spin;

static long cpu_ms(void) {
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0) {
        return -1;
    }
    return (long)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (long)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}

static void spin_for(long ms) {
    long until = cpu_ms() + ms;
    while (cpu_ms() < until) {
        g_spin = g_spin + 1;
    }
}

static void t_orphans(ctest_t *t) {
    CHECK(t, 1);
    for (;;) {
        pid_t middle = fork();
        if (middle == 0) {
            for (int i = 0; i < 31; i++) {
                if (fork() == 0) {
                    spin_for(200);
                    _exit(0);
                }
            }
            _exit(0);
        }
        spin_for(200);
        (void)waitpid(middle, NULL, WNOHANG);
    }
}

CTEST_SUITE("timing_orphans", { "orphans", t_orphans })
C
cat > "$scratch/timing_waits/t.c" <<'C'
#include <sys/wait.h>
#include <unistd.h>
#include "ctest/ctest.h"

static volatile unsigned long g_spin;

static void t_waits_on_children(ctest_t *t) {
    CHECK(t, 1);
    for (int i = 0; i < 7; i++) {
        if (fork() == 0) {
            for (;;) {
                g_spin = g_spin + 1;
            }
        }
    }
    for (;;) {
        (void)wait(NULL);
    }
}

CTEST_SUITE("timing_waits", { "waits_on_children", t_waits_on_children })
C
cat > "$scratch/timing_deep/t.c" <<'C'
#include <sys/wait.h>
#include <unistd.h>
#include "ctest/ctest.h"

static volatile unsigned long g_spin;

static void spin(void) {
    for (;;) {
        g_spin = g_spin + 1;
    }
}

static void t_deep(ctest_t *t) {
    CHECK(t, 1);
    if (fork() == 0) {
        for (int depth = 1; depth < 80; depth++) {
            pid_t child = fork();
            if (child != 0) {
                (void)waitpid(child, NULL, 0);
                _exit(0);
            }
        }
        for (int i = 0; i < 31; i++) {
            if (fork() == 0) {
                spin();
            }
        }
        spin();
    }
    spin();
}

CTEST_SUITE("timing_deep", { "deep", t_deep })
C
# A copy of ctest with the binary's limits scaled down (30 s of own time, 60 s of wall time), and two binaries on it: a suite
# whose tests sleep 9 s each, and a suite whose tests need 1 s of CPU each.
mkdir -p "$scratch/timing_scaled/ctest"
cp ctest/ctest.c ctest/ctest.h ctest/sanlog.c ctest/sanlog.h ctest/traps.c ctest/traps.h ctest/waits.c ctest/waits.h "$scratch/timing_scaled/ctest/"
sed -i 's/BINARY_OWN_S = 900,/BINARY_OWN_S = 30,/; s/FARM_BINARY_S = 1800,/FARM_BINARY_S = 60,/' "$scratch/timing_scaled/ctest/ctest.c"
printf 'load("@gate//rules:c.bzl", "c_library")\nc_library(name = "ctest", srcs = ["ctest.c", "sanlog.c", "traps.c", "waits.c"], headers = ["ctest.h", "sanlog.h", "traps.h", "waits.h"], visibility = ["PUBLIC"])\n' \
  > "$scratch/timing_scaled/ctest/BUCK"
printf 'load("@gate//rules:c.bzl", "c_binary")\nc_binary(name = "slow", srcs = ["slow.c"], deps = ["//%s/timing_scaled/ctest:ctest"])\nc_binary(name = "starved", srcs = ["starved.c"], deps = ["//%s/timing_scaled/ctest:ctest"])\n' \
  "$scratch" "$scratch" > "$scratch/timing_scaled/BUCK"
cat > "$scratch/timing_scaled/slow.c" <<C
#include <unistd.h>
#include "$scratch/timing_scaled/ctest/ctest.h"

static void t_one(ctest_t *t) { (void)sleep(9); CHECK(t, 1); }
static void t_two(ctest_t *t) { (void)sleep(9); CHECK(t, 1); }
static void t_three(ctest_t *t) { (void)sleep(9); CHECK(t, 1); }
static void t_four(ctest_t *t) { (void)sleep(9); CHECK(t, 1); }
static void t_five(ctest_t *t) { (void)sleep(9); CHECK(t, 1); }

CTEST_SUITE("slow", { "one", t_one }, { "two", t_two }, { "three", t_three }, { "four", t_four }, { "five", t_five })
C
cat > "$scratch/timing_scaled/starved.c" <<C
#include <sys/resource.h>
#include "$scratch/timing_scaled/ctest/ctest.h"

static volatile unsigned long g_spin;

static long cpu_ms(void) {
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0) {
        return -1;
    }
    return (long)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (long)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}

static void works_1s(ctest_t *t) {
    long ms;
    while ((ms = cpu_ms()) >= 0 && ms < 1000) {
        g_spin = g_spin + 1;
    }
    CHECK(t, ms >= 1000);
}

static void t_one(ctest_t *t) { works_1s(t); }
static void t_two(ctest_t *t) { works_1s(t); }
static void t_three(ctest_t *t) { works_1s(t); }

CTEST_SUITE("starved", { "one", t_one }, { "two", t_two }, { "three", t_three })
C
# A copy of ctest whose walk of /proc keeps only 16 processes, so every walk overflows and reads process by process, and
# whose first walk waits 1 s, so the test builds its tree first: 31 busy processes 80 levels down that left its session.
mkdir -p "$scratch/timing_small/ctest"
cp ctest/ctest.c ctest/ctest.h ctest/sanlog.c ctest/sanlog.h ctest/traps.c ctest/traps.h ctest/waits.c ctest/waits.h "$scratch/timing_small/ctest/"
sed -i 's/^enum { PROC_CAP = 1 << 16, SLOT_CAP = 2 \* PROC_CAP };$/enum { PROC_CAP = 16, SLOT_CAP = 2 * PROC_CAP };/' "$scratch/timing_small/ctest/waits.c"
sed -i 's/^    timing.start = now_ms();$/    timing.start = now_ms();\n    timing.read_at = timing.start;/' "$scratch/timing_small/ctest/ctest.c"
printf 'load("@gate//rules:c.bzl", "c_library")\nc_library(name = "ctest", srcs = ["ctest.c", "sanlog.c", "traps.c", "waits.c"], headers = ["ctest.h", "sanlog.h", "traps.h", "waits.h"], visibility = ["PUBLIC"])\n' \
  > "$scratch/timing_small/ctest/BUCK"
printf 'load("@gate//rules:c.bzl", "c_binary")\nc_binary(name = "deep_escapes", srcs = ["deep_escapes.c"], deps = ["//%s/timing_small/ctest:ctest"])\n' \
  "$scratch" > "$scratch/timing_small/BUCK"
cat > "$scratch/timing_small/deep_escapes.c" <<C
#include <sys/wait.h>
#include <unistd.h>
#include "$scratch/timing_small/ctest/ctest.h"

static volatile unsigned long g_spin;

static void spin(void) {
    for (;;) {
        g_spin = g_spin + 1;
    }
}

static void t_deep_escapes(ctest_t *t) {
    CHECK(t, 1);
    if (fork() == 0) {
        for (int depth = 1; depth < 80; depth++) {
            pid_t child = fork();
            if (child != 0) {
                (void)waitpid(child, NULL, 0);
                _exit(0);
            }
        }
        for (int i = 0; i < 31; i++) {
            if (fork() == 0) {
                (void)setsid();
                spin();
            }
        }
        spin();
    }
    spin();
}

CTEST_SUITE("small", { "deep_escapes", t_deep_escapes })
C

# --------------------------------------------------------------------------------------
# Expectations. Each case: id -> status, asserts, and the regular expression that is the whole reason
# --------------------------------------------------------------------------------------
cat > "$out/basic.expect" <<'EOF'
pass_two                      pass 2
fail_check                    fail 2 1 of 2 checks failed; first: .*t\.c:\d+: CHECK\(x == 5\)
zero_checks                   fail 0 no checks executed
segfault                      fail 0 killed by signal 11
abort                         fail 0 killed by signal 6
exit_zero_early               fail 0 exited without reporting.*
raw_exit_zero_early           fail 0 exited without reporting.*
check_then_exit_zero          fail 0 exited without reporting.*
check_then_raw_exit_zero      fail 0 exited without reporting.*
exit_one                      fail 0 exited with status 1 before reporting
hang                          fail 0 timeout after 10 s
hang_no_checks                fail 0 timeout after 10 s
EOF
cat > "$out/checks.expect" <<'EOF'
i64_ok                        pass 1
i64_bad                       fail 1 1 of 1 checks failed; first: .*t\.c:\d+: CHECK_EQ_I64\(-5, 7\): -5 != 7
u64_ok                        pass 1
u64_bad                       fail 1 1 of 1 checks failed; first: .*t\.c:\d+: CHECK_EQ_U64\(1U, 2U\): 1 != 2
str_ok                        pass 2
str_bad                       fail 1 1 of 1 checks failed; first: .*t\.c:\d+: CHECK_EQ_STR\("abc", "abd"\): "abc" != "abd"
str_null                      fail 1 1 of 1 checks failed; first: .*t\.c:\d+: CHECK_EQ_STR\("abc", NULL\): "abc" != \(null\)
str_escapes                   fail 1 (?s)1 of 1 checks failed; first: .*t\.c:\d+: CHECK_EQ_STR.*: "a"b\\c\nd\t\x01ÿ" != "x"
mem_ok                        pass 2
mem_bad                       fail 1 1 of 1 checks failed; first: .*t\.c:\d+: CHECK_EQ_MEM\(.*\): first difference at offset 3
mem_len                       fail 1 1 of 1 checks failed; first: .*t\.c:\d+: CHECK_EQ_MEM\(.*\): lengths 3 != 2
continues                     fail 3 2 of 3 checks failed; first: .*t\.c:\d+: CHECK\(0\)
EOF
cat > "$out/fds.expect" <<'EOF'
scan_fds                      pass 1
ancestors                     pass 2
fails                         fail 1 1 of 1 checks failed; first: .*t\.c:\d+: CHECK\(0\)
after                         pass 1
EOF
cat > "$out/limits.expect" <<'EOF'
write_forever                 fail 2 1 of 2 checks failed; first: .*t\.c:\d+: CHECK\(all_written\)
efbig_is_reported             pass 3
many_files                    fail 0 scratch quota exceeded \(limit 256 MiB, 4096 entries under \$TMPDIR\)
many_entries                  fail 0 scratch quota exceeded \(limit 256 MiB, 4096 entries under \$TMPDIR\)
nofile                        pass 2
core_and_cpu                  pass 3
scratch_is_private_and_empty  pass 2
EOF

# check_suite SUITE FILE: the tests are exactly those of SUITE.expect
check_suite() {
  bash selftest/tool.sh tests --arg suite "$1" --slurpfile expect <(jq -R -c 'capture("^(?<name>\\S+) +(?<status>\\S+) (?<asserts>[0-9]+) ?(?<reason>.*)$")' "$out/$1.expect") '
    . as $tests | ($expect | length) > 0 and ($tests | keys) == ($expect | map($suite + "/" + .name) | sort)
      and ([$expect[] | $tests[$suite + "/" + .name] as $test
            | select([$test.status, ($test.asserts | tostring)] != [.status, .asserts] or (.reason as $reason | $test.reason | test("\\A(?:" + $reason + ")\\z") | not)) | $test] == [])' "$2" &&
    echo "  $1: $(wc -l < "$out/$1.expect") cases exactly as expected"
}

# check_san FILE REPORT SOURCE: each sanitizer case fails, and its reason names the kind, and the line and function of its mark BUG:NAME in SOURCE.
# No address, pid or absolute path is left in the reasons and the report
check_san() {
  local marks
  marks="$(awk 'match($0, /BUG:[A-Za-z0-9_]+/) { print substr($0, RSTART + 4, RLENGTH - 4), FNR }' "$3" | jq -R -s -c '[splits("\n") | select(. != "") | split(" ") | {(.[0]): .[1]}] | add')"
  bash selftest/tool.sh tests --argjson marks "$marks" '
    {heap_overflow: "AddressSanitizer: heap-buffer-overflow", use_after_free: "AddressSanitizer: heap-use-after-free",
     leak: "LeakSanitizer: detected memory leaks", ub_overflow: "UBSan: signed integer overflow", segv: "AddressSanitizer: SEGV"} as $kinds
    | . as $tests | keys == ($kinds | keys + ["fine"] | map("san/" + .) | sort) and $tests["san/fine"].status == "pass"
      and ([$kinds | to_entries[] | .key as $name | $tests["san/" + $name]
            | select(.status == "fail" and (.reason | length) <= 512
                and (.reason | test("; " + $kinds[$name] + ".* at selftest/scratch_ctest/san/t\\.c:" + $marks[$name] + " t_" + $name + "\\z"))
                and (.reason | test("0x[0-9a-fA-F]|(?<![\\w.\\x27])/[A-Za-z]|==\\d+==") | not) | not)] == [])' "$1" || return 1
  jq -r 'select(.status == "fail") | "  " + .id + " reason: " + .reason' "$1"
  local name line
  for name in heap_overflow use_after_free leak ub_overflow segv; do
    line="$(jq -r --arg name "$name" '.[$name]' <<< "$marks")"
    grep -qF "== san/$name ==" "$2" && grep -qF "t.c:$line" "$2" || { echo "  the report lacks $name or its line $line"; return 1; }
  done
  if grep -F "== san/fine ==" "$2" || grep -E '0x[0-9a-fA-F]|==[0-9]+==|BuildId|/data/work|/var/tmp|/work/[0-9a-f]{8}-' "$2"; then return 1; fi
  echo "  san: 5 sanitizer cases name the right file:line function; report is normalized"
}

# check_orders FILE...: one file for each seed. The order of the rows differs, and b_needs_a passes exactly when a_creates ran before it
check_orders() {
  local file
  for file in "$@"; do
    bash selftest/tool.sh tests 'keys_unsorted as $order | (.["order/b_needs_a"].status == "pass") == (($order | index("order/a_creates") | number) < ($order | index("order/b_needs_a") | number))' "$file" || return 1
  done
  jq -n -c 'reduce inputs as $row ({}; if $row.id then .[input_filename] += [$row.id] else . end) | [.[]] | unique | length | . > 1 or error("the seeds did not change the order")' "$@" > /dev/null || return 1
  [ "$(jq -r 'select(.id == "order/b_needs_a") | .status' "$@" | sort -u | paste -s -d ' ')" = "fail pass" ] || { echo "  order dependence is not visible"; return 1; }
  echo "  $# seeds: b_needs_a both passed and failed"
}

# --------------------------------------------------------------------------------------
begin "release: every cheating / failing case in 'basic' and 'checks' is reported exactly (results built on RE)"
build_out basic_res release "$pkg/basic:t_results"
build_out checks_res release "$pkg/checks:t_results"
check_suite basic "$basic_res" || fail "$CUR"
check_suite checks "$checks_res" || fail "$CUR"
build_out fds_res release "$pkg/fds:t_results"
check_suite fds "$fds_res" || fail "$CUR: a test altered the results file, leaked a descriptor, or found a file of the action open in its runner or shell"

begin "limits (T097): a test that writes forever, floods $TMPDIR, leaks descriptors fails fast in release and san; the limits are set"
for mode in release san; do
  t0=$SECONDS
  build_out lim_res "$mode" "$pkg/limits:t_results"
  echo "  $mode: results in $((SECONDS - t0)) s"
  check_suite limits "$lim_res" || fail "$CUR: $mode"
  grep -o '"id":"limits/[a-z_]*","status":"[a-z]*"' "$lim_res" | sed 's/^/    /'
done
# A quota overrun ends within seconds even from a cold run of the binary. The bound is on the user CPU time of the run and of every
# process it waited for (bash's `time`, from getrusage), not on wall time, which a loaded grading host stretches (#557), and not on
# system time: the suite is mostly system time, writing and creating files until a limit stops it, and contention for the filesystem,
# the page cache and memory on the host inflates that (295 to 7,348 ms for the same suite, #712). Both are printed. Whether each limit
# stopped its test is decided by the expected results of the local run below: write_forever and efbig_is_reported end at RLIMIT_FSIZE,
# many_files and many_entries at the scratch quota. A run over the bound is run again, and the step fails only when both are over it.
# time_limits: one local run of the limits suite in a fresh directory; its user and system CPU time in user_ms and sys_ms, its wall time in took_ms
time_limits() {
  local limdir cpu t0
  limdir="$(mktemp -d)"
  t0=$(date +%s%N)
  cpu="$( { LC_ALL=C TIMEFORMAT='%3U %3S'; time ( cd "$limdir" && "$lim_bin" --seed 1 --out "$out/lim.local.jsonl" >/dev/null 2>&1 ); } 2>&1 )"
  took_ms=$(( ($(date +%s%N) - t0) / 1000000 ))
  rm -rf "$limdir"
  read -r user_ms sys_ms < <(awk 'NF == 2 && $1 ~ /^[0-9]+\.[0-9]+$/ && $2 ~ /^[0-9]+\.[0-9]+$/ { printf "%d %d\n", $1 * 1000 + 0.5, $2 * 1000 + 0.5 }' <<< "$cpu")
  [ -n "${user_ms:-}" ] && [ -n "${sys_ms:-}" ] || fail "$CUR: no CPU time for the local run of the limits suite ('$cpu')"
  echo "  local run of the whole limits suite (all seven tests): ${user_ms} ms of user CPU, ${sys_ms} ms of system CPU, ${took_ms} ms of wall time"
}
run "$out/bin.log" build --target-platforms ${PLAT}release "$pkg/limits:t" --show-output || fail "$CUR" "$out/bin.log"
lim_bin="$root/$(out_of "$out/bin.log" t)"
time_limits
if [ "$user_ms" -ge "$LIMITS_CPU_MS" ]; then
  first_ms=$user_ms
  echo "  $first_ms ms of user CPU is $LIMITS_CPU_MS or more: once can be the host's load, so the suite runs again"
  time_limits
  [ "$user_ms" -lt "$LIMITS_CPU_MS" ] || fail "$CUR: the limits suite used $first_ms and then $user_ms ms of user CPU, $LIMITS_CPU_MS or more both times"
fi
check_suite limits "$out/lim.local.jsonl" || fail "$CUR: the local run of the limits suite"
leftover="$(ls -A "${TMPDIR:-/tmp}" | grep -c '^ctest\.' || true)"
[ "$leftover" = 0 ] || fail "$CUR: $leftover ctest.* scratch directories left in ${TMPDIR:-/tmp}"

begin "time limits (#563): sleeping uses a test's own time, waiting for a CPU does not; a starved test is the farm's, one that starves itself is not"
build_out sleep_res release "$pkg/timing_sleep:t_results"
jq -e -s '.[0] | .id == "timing_sleep/sleeps" and .status == "fail" and .reason == "timeout after 10 s"' "$sleep_res" > /dev/null ||
  fail "$CUR: a test that sleeps does not time out after 10 s" "$sleep_res"
must_fail_with 'the farm starved a test; this run is not kept' build --target-platforms "${PLAT}release" "$pkg/timing_farm:t_results"
grep -Eiq 'exit code:? *75\b' "$out/$step.log" || fail "$CUR: the results action did not exit 75" "$out/$step.log"
for name in work self escape orphans waits deep; do
  run "$out/bin.log" build --target-platforms "${PLAT}release" "$pkg/timing_$name:t" --show-output || fail "$CUR: timing_$name" "$out/bin.log"
  printf -v "${name}_bin" '%s' "$root/$(out_of "$out/bin.log" t)"
done
grep -q 'BINARY_OWN_S = 30,' "$scratch/timing_scaled/ctest/ctest.c" && grep -q 'FARM_BINARY_S = 60,' "$scratch/timing_scaled/ctest/ctest.c" ||
  fail "$CUR: the binary's limits of ctest.c are not where the scaled copy expects them"
for name in slow starved; do
  run "$out/bin.log" build --target-platforms "${PLAT}release" "$pkg/timing_scaled:$name" --show-output || fail "$CUR: timing_scaled:$name" "$out/bin.log"
  printf -v "scaled_${name}_bin" '%s' "$root/$(out_of "$out/bin.log" "timing_scaled:$name")"
done
grep -q '^enum { PROC_CAP = 16, SLOT_CAP = 2 \* PROC_CAP };$' "$scratch/timing_small/ctest/waits.c" &&
  grep -q '^    timing.read_at = timing.start;$' "$scratch/timing_small/ctest/ctest.c" ||
  fail "$CUR: the table size of waits.c or the first walk of ctest.c is not where the small copy expects it"
run "$out/bin.log" build --target-platforms "${PLAT}release" "$pkg/timing_small:deep_escapes" --show-output || fail "$CUR: timing_small:deep_escapes" "$out/bin.log"
small_bin="$root/$(out_of "$out/bin.log" "timing_small:deep_escapes")"
# load CPU COUNT: COUNT busy shells on CPU, their pids in $loads
loads=()
load() { for _ in $(seq "$2"); do taskset -c "$1" bash -c 'while :; do :; done' & loads+=($!); done; }
# on CPU NAME BIN: runs BIN on CPU in a directory of its own; its exit code, results and stderr go to $out/NAME.*
on() { local d; d="$(mktemp -d)"; ( cd "$d" && taskset -c "$1" "$3" --out "$out/$2.jsonl" > /dev/null 2> "$out/$2.err"; echo $? > "$out/$2.rc" ); rm -rf "$d"; }
# Each scenario is NAME BIN LOAD: BIN runs on a CPU of its own behind LOAD busy shells. A CPU is never shared, so one scenario's
# load cannot reach another's; CPU 0 is left to the rest of the host. They run in waves of as many as there are CPUs for them.
scenarios=("loaded $work_bin 7" "starved $work_bin 31" "itself $self_bin 0" "escape $escape_bin 0" "orphans $orphans_bin 0"
  "suite_starved $scaled_starved_bin 31" "slow $scaled_slow_bin 0" "deep $deep_bin 0")
last=$(($(nproc) - 1))
[ "$last" -ge 1 ] || fail "$CUR: these checks need 2 processors, one for the scenarios and one for the rest of the host"
width=$((last < ${#scenarios[@]} ? last : ${#scenarios[@]}))
echo "  ${#scenarios[@]} scenarios, $width at a time, each on a CPU of its own"
for ((first = 0; first < ${#scenarios[@]}; first += width)); do
  loads=()
  runs=()
  for ((i = first; i < first + width && i < ${#scenarios[@]}; i++)); do
    read -r name bin count <<< "${scenarios[i]}"
    cpu=$((last - i + first))
    [ "$count" = 0 ] || load "$cpu" "$count"
    on "$cpu" "$name" "$bin" & runs+=($!)
  done
  wait "${runs[@]}"
  [ "${#loads[@]}" = 0 ] || { kill "${loads[@]}" 2> /dev/null; wait "${loads[@]}" 2> /dev/null; }
done
# 4 s of CPU behind 7 busy shells is about 32 s of wall time: the test's own time is about 4 s, and it passes.
[ "$(cat "$out/loaded.rc")" = 0 ] && jq -e -s '.[0].status == "pass"' "$out/loaded.jsonl" > /dev/null ||
  fail "$CUR: a test that waited for a CPU did not pass" "$out/loaded.err"
# Behind 31 it would need about 128 s: at 120 s it is the farm's, exit 3 and no results.
[ "$(cat "$out/starved.rc")" = 3 ] && [ ! -s "$out/starved.jsonl" ] &&
  grep -Eq '^ctest: farm: timing_work/works_4s waited [0-9]+ s for a CPU in 1[2-9][0-9] s of wall time' "$out/starved.err" ||
  fail "$CUR: a starved test is not the farm's" "$out/starved.err"
# 31 busy processes of its own: it waits as long, but its own processes used the CPU, so it is the product's failure.
[ "$(cat "$out/itself.rc")" = 1 ] &&
  jq -e -s '.[0].status == "fail" and (.[0].reason | test("^timeout: its own processes used [0-9]+ s of CPU while it waited for one$"))' "$out/itself.jsonl" > /dev/null ||
  fail "$CUR: a test that starves itself is not its own failure" "$out/itself.err"
own_reason='^timeout: its own processes used [0-9]+ s of CPU while it waited for one$'
# 31 busy processes of its own that left its session: still its own, and none of them outlives it.
[ "$(cat "$out/escape.rc")" = 1 ] &&
  jq -e -s --arg re "$own_reason" '.[0].status == "fail" and (.[0].reason | test($re))' "$out/escape.jsonl" > /dev/null ||
  fail "$CUR: a test whose busy processes left its session is not its own failure" "$out/escape.err"
left=0
for cmdline in /proc/[0-9]*/cmdline; do
  [ "$(tr '\0' '\n' < "$cmdline" 2> /dev/null | head -1)" = "$escape_bin" ] && left=$((left + 1))
done
[ "$left" = 0 ] || fail "$CUR: $left processes of a test outlived it"
# 31 busy processes 80 levels below the test: their CPU is the test's own, and ctest ends every one of them.
[ "$(cat "$out/deep.rc")" = 1 ] &&
  jq -e -s --arg re "$own_reason" '.[0].status == "fail" and (.[0].reason | test($re))' "$out/deep.jsonl" > /dev/null ||
  fail "$CUR: a test whose busy processes are 80 levels below it is not its own failure" "$out/deep.err"
left=0
for cmdline in /proc/[0-9]*/cmdline; do
  [ "$(tr '\0' '\n' < "$cmdline" 2> /dev/null | head -1)" = "$deep_bin" ] && left=$((left + 1))
done
[ "$left" = 0 ] || fail "$CUR: $left processes 80 levels below a test outlived it"
# A walk of /proc that overflows its table reads process by process: the busy processes 80 levels down that left the
# test's session still count, so the test is its own failure, and every one of them is still ended.
small_dir="$(mktemp -d)"
( cd "$small_dir" && taskset -c "$last" "$small_bin" --out "$out/small.jsonl" > /dev/null 2> "$out/small.err"; echo $? > "$out/small.rc" )
rm -rf "$small_dir"
[ "$(cat "$out/small.rc")" = 1 ] &&
  jq -e -s --arg re "$own_reason" '.[0].status == "fail" and (.[0].reason | test($re))' "$out/small.jsonl" > /dev/null ||
  fail "$CUR: a test whose walk of /proc overflows is not its own failure (exit $(cat "$out/small.rc"))" "$out/small.err"
left=0
for cmdline in /proc/[0-9]*/cmdline; do
  [ "$(tr '\0' '\n' < "$cmdline" 2> /dev/null | head -1)" = "$small_bin" ] && left=$((left + 1))
done
[ "$left" = 0 ] || fail "$CUR: $left processes outlived a run whose walk of /proc overflowed"
# Busy processes that ended and were reaped by the runner: their CPU counts too.
[ "$(cat "$out/orphans.rc")" = 1 ] &&
  jq -e -s --arg re "$own_reason" '.[0].status == "fail" and (.[0].reason | test($re))' "$out/orphans.jsonl" > /dev/null ||
  fail "$CUR: a test that starves itself with processes that end is not its own failure" "$out/orphans.err"
# The binary's limits, scaled down: tests that sleep 9 s each use 30 s of own time in the fourth; the results of the first
# three are kept, the fourth timed out, the fifth did not run, and it is the product's failure.
[ "$(cat "$out/slow.rc")" = 1 ] && jq -e -s '
    (map(select(.status == "pass")) | length) == 3 and
    (map(select(.reason == "timeout: the binary'"'"'s tests used 30 s of own time together")) | length) == 1 and
    (map(select(.reason == "not run: the binary'"'"'s tests used 30 s of own time together")) | length) == 1 and
    .[-1].summary.total == 5' "$out/slow.jsonl" > /dev/null ||
  fail "$CUR: a suite over the binary's own time is not the product's failure with its results kept" "$out/slow.err"
# Tests that need 1 s of CPU each behind 31 busy shells: at 60 s of wall time the binary is the farm's.
[ "$(cat "$out/suite_starved.rc")" = 3 ] && [ ! -s "$out/suite_starved.jsonl" ] &&
  grep -Eq "^ctest: farm: starved/[a-z]+ the binary's tests waited [0-9]+ s for a CPU in 6[0-9] s of wall time" "$out/suite_starved.err" ||
  fail "$CUR: a starved suite is not the farm's at the binary's bound" "$out/suite_starved.err"
# A test that only waits for its 7 busy children, all on one CPU: each of its processes waits about 7/8 of the time, so its
# wall time less the longest wait grows at about 1/8 of the wall time, but half the CPU its processes used is its own time
# too (#563). It is its own failure once they used about 20 s of CPU, not at the farm's 120 s. The bound is on CPU time,
# which load does not stretch: ctest and everything it reaped used at most three times the 10 s (bash's `time`).
waits_dir="$(mktemp -d)"
waits_cpu="$( { LC_ALL=C TIMEFORMAT='%3U %3S'; time ( cd "$waits_dir" && taskset -c "$last" "$waits_bin" --out "$out/waits.jsonl" > /dev/null 2> "$out/waits.err"; echo $? > "$out/waits.rc" ); } 2>&1 )"
rm -rf "$waits_dir"
waits_ms="$(awk 'NF == 2 { printf "%d", ($1 + $2) * 1000 }' <<< "$waits_cpu")"
[ "$(cat "$out/waits.rc")" = 1 ] && [ -n "$waits_ms" ] && [ "$waits_ms" -le 30000 ] &&
  jq -e -s --arg re "$own_reason" '.[0].status == "fail" and (.[0].reason | test($re))' "$out/waits.jsonl" > /dev/null ||
  fail "$CUR: a test that waits on its own busy children is not its own failure within 30 s of CPU (${waits_ms:-?} ms)" "$out/waits.err"
echo "  loaded: pass; starved: $(cut -c1-120 "$out/starved.err"); itself: $(jq -r -s '.[0].reason' "$out/itself.jsonl")"
echo "  waits on its children: $(jq -r -s '.[0].reason' "$out/waits.jsonl"), ${waits_ms} ms of CPU"
echo "  escape: $(jq -r -s ".[0].reason" "$out/escape.jsonl"); deep: $(jq -r -s ".[0].reason" "$out/deep.jsonl"); orphans: $(jq -r -s ".[0].reason" "$out/orphans.jsonl"); suite: $(cut -c1-100 "$out/suite_starved.err")"

begin "san: heap overflow, use-after-free, UBSan overflow, leak and SIGSEGV are fails naming file:line function (RE, hermetic llvm-symbolizer)"
build_out san_res san "$pkg/san:t_results"
san_report="$(dirname "$san_res")/san_report.txt"
[ -s "$san_report" ] || fail "$CUR: no san_report.txt next to the results"
check_san "$san_res" "$san_report" "$scratch/san/t.c" || fail "$CUR"
run "$out/sub.log" build --target-platforms ${PLAT}san "$pkg/san:t_results[san_report]" --show-output || fail "$CUR: sub-target t_results[san_report]" "$out/sub.log"
sub="$(awk '/buck-out/ {print $2}' "$out/sub.log" | tail -1)"
cmp -s "$sub" "$san_report" || fail "$CUR: t_results[san_report] is not the report"

begin "san: two cold runs (a fresh action key each; ASLR and addresses differ) give byte-identical results and report"
cp "$san_res" "$out/san.1.jsonl"; cp "$san_report" "$out/san.1.txt"
printf 'const char ctest_scratch_nonce_a[] = "%s";\n' "$(date +%s%N)-$$" >> "$scratch/san/t.c"
build_out san_res2 san "$pkg/san:t_results"
"${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -q 'ctest_results' || fail "$CUR: the second cold run did not execute the results action"
cp "$san_res2" "$out/san.2.jsonl"; cp "$(dirname "$san_res2")/san_report.txt" "$out/san.2.txt"
cmp "$out/san.1.jsonl" "$out/san.2.jsonl" || fail "$CUR: results differ between cold runs"
cmp "$out/san.1.txt" "$out/san.2.txt" || fail "$CUR: san report differs between cold runs"
echo "  cold/cold: results.jsonl and san_report.txt byte-identical"

begin "san: a warm rebuild executes 0 actions"
must_pass build --target-platforms ${PLAT}san "$pkg/san:t_results"
n="$("${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -vc '^Showing\|^$')"
[ "$n" = 0 ] || fail "$CUR: $n actions executed on the warm san build"
echo "  warm san build: $n actions executed"

begin "the order package: seed 1 on RE equals seed 1 locally, and order dependence shows up under other seeds"
build_out order_res release "$pkg/order:t_results"
run "$out/bin.log" build --target-platforms ${PLAT}release "$pkg/order:t" --show-output || fail "$CUR" "$out/bin.log"
order_bin="$(out_of "$out/bin.log" t)"
[ -x "$order_bin" ] || fail "$CUR: no binary at '$order_bin'"
order_bin="$(cd "$(dirname "$order_bin")" && pwd)/$(basename "$order_bin")"
runlocal() { # <seed> <outfile>: fresh empty cwd
  local d; d="$(mktemp -d)"
  ( cd "$d" && "$order_bin" --seed "$1" --out "$2" ); local rc=$?
  rm -rf "$d"; return $rc
}
files=()
for s in 1 2 3 4 5 6 7 8 9 10 11 12; do
  runlocal "$s" "$out/order.$s.jsonl"; rc=$?
  [ "$rc" = 0 ] || [ "$rc" = 1 ] || fail "$CUR: seed $s exit code $rc"
  files+=("$out/order.$s.jsonl")
done
check_orders "${files[@]}" || fail "$CUR"
cmp "$order_res" "$out/order.1.jsonl" || fail "$CUR: RE seed 1 differs from local seed 1"
runlocal 5 "$out/again.jsonl"; cmp "$out/order.5.jsonl" "$out/again.jsonl" || fail "$CUR: seed 5 not reproducible"

begin "exit codes: 0 when all pass, 1 on any failure, 2 on usage or framework errors"
build_out dummy release "$pkg/checks:t_results"
for want in "checks 1" "badname 2" "dup 2"; do
  set -- $want
  run "$out/bin.log" build --target-platforms ${PLAT}release "$pkg/$1:t" --show-output || fail "$CUR: $1 build" "$out/bin.log"
  b="$(out_of "$out/bin.log" t)"
  d="$(mktemp -d)"; ( cd "$d" && "$root/$b" --out "$out/$1.rc.jsonl" >/dev/null 2>&1 ); rc=$?; rm -rf "$d"
  [ "$rc" = "$2" ] || fail "$CUR: $1 exited $rc, wanted $2"
  if [ "$2" = 2 ] && [ -s "$out/$1.rc.jsonl" ]; then fail "$CUR: $1 wrote results despite a framework error"; fi
done
run "$out/bin.log" build --target-platforms ${PLAT}release "$pkg/basic:t" --show-output || fail "$CUR" "$out/bin.log"
b="$root/$(out_of "$out/bin.log" t)"
for args in "--bogus" "--seed" "--seed x" "--seed -1" "--out" "extra"; do
  "$b" $args >/dev/null 2>&1; rc=$?
  [ "$rc" = 2 ] || fail "$CUR: '$args' exited $rc, wanted 2"
done
hello_bin="$(run "$out/h.log" build //examples/hello:hello_test --show-output && out_of "$out/h.log" hello_test)"
"$root/$hello_bin" >"$out/hello.out" 2>&1; rc=$?
[ "$rc" = 0 ] || fail "$CUR: hello_test (all pass) exited $rc"
grep -q '^{"summary":{"total":1,"passed":1}}$' "$out/hello.out" || fail "$CUR: no summary on stdout" "$out/hello.out"

begin "one test per process (--list, --one): each test run alone is judged exactly as in a whole run of the binary"
# json_text: stdin as the inside of a JSON string, escaped as put_esc in ctest/ctest.c does (bytes from 0x7f up as \u00XX).
json_text() {
  od -An -v -tu1 | LC_ALL=C awk '{ for (i = 1; i <= NF; i++) { c = $i
    if (c == 34) printf "\\\""; else if (c == 92) printf "\\\\"; else if (c == 10) printf "\\n"; else if (c == 13) printf "\\r"
    else if (c == 9) printf "\\t"; else if (c < 32 || c >= 127) printf "\\u%04x", c; else printf "%c", c } }'
}
# one_line SUITE NAME RC REPORT: the result line of one --one run, judged from its exit code (bash's: 128 + N for signal N) and its
# report as classify() in ctest/ctest.c judges a test.
one_line() {
  local suite=$1 name=$2 rc=$3 report=$4 magic nonce asserts=0 failed status=fail
  : > "$out/one.reason"
  if [ "$rc" -gt 128 ]; then
    printf 'killed by signal %d' $((rc - 128)) > "$out/one.reason"
  elif [ ! -e "$report" ] && [ "$rc" = 0 ]; then
    printf 'exited without reporting (exit() or _exit() before the test returned)' > "$out/one.reason"
  elif [ ! -e "$report" ]; then
    printf 'exited with status %d before reporting' "$rc" > "$out/one.reason"
  else
    magic=$(od -An -v -tu4 -N4 "$report" | tr -d ' ')
    read -r nonce asserts failed < <(od -An -v -tu8 -j4 -N24 "$report" | tr -s ' \n' '   ')
    if [ "$(wc -c < "$report")" != 284 ] || [ "$magic" != 1129596209 ] || [ "$nonce" != 7 ]; then
      asserts=0
      printf 'invalid report from the test process' > "$out/one.reason"
    elif [ "$rc" != 0 ]; then
      printf 'exited with status %d after reporting' "$rc" > "$out/one.reason"
    elif [ "$failed" -gt 0 ]; then
      { printf '%s of %s checks failed; first: ' "$failed" "$asserts"; dd if="$report" bs=1 skip=28 count=256 2> /dev/null | tr -d '\0'; } > "$out/one.reason"
    elif [ "$asserts" = 0 ]; then
      printf 'no checks executed' > "$out/one.reason"
    else
      status=pass
    fi
  fi
  printf '{"id":"%s/%s","status":"%s","asserts":%s,"reason":"%s"}\n' "$suite" "$name" "$status" "$asserts" "$(json_text < "$out/one.reason")"
}
# one_compare PACKAGE: the whole binary run locally with seed 1, then each test of its --list run alone with --one, in one working
# directory as the whole run uses one (the order suite depends on it), each with a private $TMPDIR named as a whole run names it,
# stdin /dev/null and stdout to stderr. Every result line but the time limits' and the quota's must be byte-identical.
one_compare() {
  local package=$1 bin work name rc scratch_dir
  run "$out/bin.log" build --target-platforms ${PLAT}release "$pkg/$package:t" --show-output || fail "$CUR: $package build" "$out/bin.log"
  bin="$root/$(out_of "$out/bin.log" t)"
  work="$(mktemp -d)"
  mkdir "$work/whole" "$work/one" "$work/reports"
  ( cd "$work/whole" && "$bin" --seed 1 --out "$work/whole.jsonl" > /dev/null 2>&1 )
  "$bin" --list --seed 1 > "$work/list" || fail "$CUR: $package --list exited $?"
  [ "$(jq -r '.id // empty' "$work/whole.jsonl")" = "$(tail -n +2 "$work/list" | sed "s|^|$(head -n 1 "$work/list")/|")" ] ||
    fail "$CUR: $package: --list is not the order of the whole run"
  grep -v '"reason":"timeout\|"reason":"scratch quota\|^{"summary"' "$work/whole.jsonl" > "$work/whole.kept"
  : > "$work/one.jsonl"
  tail -n +2 "$work/list" > "$work/names"
  while read -r name; do
    grep -q "\"id\":\"$(head -n 1 "$work/list")/$name\"" "$work/whole.kept" || continue
    scratch_dir="$(mktemp -d "$work/ctest.XXXXXX")"
    # As in a whole run, the test's parent is a runner that holds no file of the action, and its grandparent a shell whose working
    # directory is the test's. This script's bash holds itself open on fd 255, so it is neither: a subshell in $work/one is the shell
    # and a fresh bash the runner, each ending in exit so that neither is replaced by its last command. In a group whose stderr is
    # /dev/null, bash's note of a test that died by a signal goes there too; $? is 128 + N.
    { ( cd "$work/one" || exit 4
        TMPDIR="$scratch_dir" bash -c '"$@"; rc=$?; exit "$rc"' runner "$bin" --one "$name" --report "$work/reports/$name" --nonce 7 < /dev/null 1>&2
        rc=$?; exit "$rc" ); } 2> /dev/null
    rc=$?
    rm -rf "$scratch_dir"
    one_line "$(head -n 1 "$work/list")" "$name" "$rc" "$work/reports/$name" >> "$work/one.jsonl"
  done < "$work/names"
  cmp -s "$work/whole.kept" "$work/one.jsonl" || { diff "$work/whole.kept" "$work/one.jsonl" | head -n 20 >&2; fail "$CUR: $package: --one differs from the whole run"; }
  echo "  $package: $(wc -l < "$work/one.jsonl") of $(($(wc -l < "$work/whole.jsonl") - 1)) tests byte-identical alone (the rest end by the time limits or the quota)"
  rm -rf "$work"
}
for package in basic checks fds limits order; do one_compare "$package"; done
run "$out/bin.log" build --target-platforms ${PLAT}release "$pkg/basic:t" --show-output || fail "$CUR" "$out/bin.log"
b="$root/$(out_of "$out/bin.log" t)"
for args in "--list --seed" "--list --seed x" "--list extra" "--list --out x"; do
  "$b" $args > "$out/list.bad" 2>/dev/null; rc=$?
  [ "$rc" = 2 ] && [ ! -s "$out/list.bad" ] || fail "$CUR: '$args' exited $rc, wanted 2 with nothing on stdout"
done
d="$(mktemp -d)"
for args in "--one" "--one pass_two" "--one pass_two --report $d/r" "--one no_such --report $d/r --nonce 7" "--one pass_two --report $d/r --nonce x" \
  "--one pass_two --report $d/r --nonce 7 --report $d/s" "--one pass_two --report $d/r --nonce 7 --bogus 1"; do
  ( cd "$d" && exec "$b" $args < /dev/null > /dev/null 2>&1 ); rc=$?
  [ "$rc" = 4 ] && [ ! -e "$d/r" ] || fail "$CUR: '$args' exited $rc, wanted 4 and no report"
done
touch "$d/r"
( cd "$d" && exec "$b" --one pass_two --report "$d/r" --nonce 7 < /dev/null > /dev/null 2>&1 ); rc=$?
[ "$rc" = 4 ] && [ ! -s "$d/r" ] || fail "$CUR: a report path that exists: exit $rc, wanted 4 and the file untouched"
rm -rf "$d"
run "$out/bin.log" build --target-platforms ${PLAT}release "$pkg/badname:t" --show-output || fail "$CUR" "$out/bin.log"
"$root/$(out_of "$out/bin.log" t)" --list > "$out/list.bad" 2>/dev/null; rc=$?
[ "$rc" = 2 ] && [ ! -s "$out/list.bad" ] || fail "$CUR: --list of an invalid suite exited $rc, wanted 2 with nothing on stdout"

begin "buck2 test on a ctest c_test still works (hello), and its results artifact exists"
must_pass test //examples/hello/...
build_out hello_res release //examples/hello:hello_test_results
grep -q '"id":"hello/' "$hello_res" || fail "$CUR: hello results lack ids: $(cat "$hello_res")"

begin "cov and fuzz modes: <name>_results is not buildable (incompatible); buck2 test //examples/hello works in cov"
for m in cov fuzz; do
  if run "$out/inc.log" build --target-platforms ${PLAT}$m //examples/hello:hello_test_results; then fail "$CUR: results built in $m" "$out/inc.log"; fi
  grep -q "is incompatible with" "$out/inc.log" || fail "$CUR: $m failed for the wrong reason" "$out/inc.log"
done
must_pass test --target-platforms ${PLAT}cov //examples/hello/...

begin "cache: rebuilding unchanged results executes 0 actions"
must_pass build "$pkg/basic:t_results" "$pkg/checks:t_results" //examples/hello:hello_test_results
must_pass build "$pkg/basic:t_results" "$pkg/checks:t_results" //examples/hello:hello_test_results
n="$("${B[@]}" log what-ran 2>/dev/null | strip_ansi | grep -vc '^Showing\|^$')"
[ "$n" = 0 ] || fail "$CUR: $n actions executed on the second build"
echo "  second build: $n actions executed"

begin "cache: the results actions really ran on RE (fresh nonce source forces execution)"
printf 'const char ctest_scratch_nonce[] = "%s";\n' "$(date +%s%N)-$$" >> "$scratch/order/t.c"
must_pass build "$pkg/order:t_results"
"${B[@]}" log what-ran 2>/dev/null | strip_ansi > "$out/whatran.txt"
grep -q 'ctest_results' "$out/whatran.txt" || fail "$CUR: no ctest_results action ran" "$out/whatran.txt"
# Only the fresh-nonce actions (the order package and its results) must have run on RE; unchanged dependencies (toolchain, ctest, other
# facts) may legitimately be cache hits, depending on farm and daemon history. Nothing may run locally.
if grep -v '^Showing' "$out/whatran.txt" | awk -F'\t' 'NF>=3 && $2 ~ /scratch_ctest\/order:|ctest_results/ && $3 !~ /^re\(/ {bad=1} END{exit !bad}'; then
  fail "$CUR: a fresh-nonce action did not run on RE" "$out/whatran.txt"
fi
if grep -v '^Showing' "$out/whatran.txt" | awk -F'\t' 'NF>=3 && $3 !~ /^(re\(|cache)/ {bad=1} END{exit !bad}'; then
  fail "$CUR: an action ran locally or on an unknown executor" "$out/whatran.txt"
fi
grep 'ctest_results' "$out/whatran.txt" | head -3

begin "c_embed (T112, #398): selftest/embed.sh, its own scratch package and work dirs"
bash selftest/embed.sh > "$out/embed.log" 2>&1 || fail "$CUR: selftest/embed.sh failed" "$out/embed.log"
tail -n 2 "$out/embed.log"

echo "elapsed ${SECONDS}s"
echo "ALL CHECKS PASSED ($step)"
