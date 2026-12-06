#define _POSIX_C_SOURCE 200809L

#include "isolate_cases.h"

#include "isolate.h"
#include "isolate_attempts.h"
#include "isolate_case_run.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/seccomp.h>
#include <netinet/in.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

long syscall(long number, ...);

enum { text_bytes = 128, number_bytes = 24, report_bytes = 64, number_offset = 0 };

enum { short_limit_ms = 500, long_limit_ms = 20000, spin_ms = 200, spin_code = 7, least_used_ms = 150 };

static volatile long marker = 4242;
static char quiet_sanitizer[] = "ASAN_OPTIONS=symbolize=0";
static char *const quiet_environment[] = {quiet_sanitizer, NULL};

static struct sock_filter fork_rules[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, number_offset),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone, 2, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone3, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
};

static struct sock_filter no_landlock_rules[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, number_offset),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_landlock_create_ruleset, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};

static const struct sock_fprog no_fork = {.len = sizeof fork_rules / sizeof fork_rules[0], .filter = fork_rules};
static const struct sock_fprog no_landlock = {.len = sizeof no_landlock_rules / sizeof no_landlock_rules[0], .filter = no_landlock_rules};

static void show(const char *path)
{
    char line[text_bytes];
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return;
    }
    while (fgets(line, sizeof line, file) != NULL) {
        printf("#   %s: %s", path, line);
    }
    fclose(file);
}

struct isolate_fate case_run_attempt(const struct case_world *world, const struct attempt_run *run)
{
    const char *arguments[case_word_capacity + 3] = {world->self, "attempt"};
    memcpy(arguments + 2, run->words, sizeof run->words);
    int out = open("scratch/out", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    int err = open("scratch/err", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    struct isolate_plan plan = {arguments, run->environment, "scratch", {out, err, run->status_fd}, run->filter, false, run->readable};
    struct isolate_child child;
    struct isolate_fate fate;
    memset(&fate, 0, sizeof fate);
    fate.kind = isolate_failed;
    if (isolate_start(&plan, &child) && isolate_go(&child)) {
        fate = isolate_finish(&child, run->limit_ms > 0 ? run->limit_ms : long_limit_ms, NULL);
    } else {
        fate.code = child.error;
        printf("# set-up failed: %s\n", strerror(child.error));
    }
    close(out);
    close(err);
    return fate;
}

bool case_fate_is(struct isolate_fate fate, enum isolate_kind kind, int code)
{
    bool right = fate.kind == kind && fate.code == code;
    if (!right) {
        printf("# fate %d with code %d, wanted %d with code %d\n", (int)fate.kind, fate.code, (int)kind, code);
        show("scratch/out");
        show("scratch/err");
    }
    return right;
}

bool case_held(const struct case_world *world, const struct attempt_run *run)
{
    return case_fate_is(case_run_attempt(world, run), isolate_exited, attempt_held);
}

bool case_make_file(const char *path, int flags)
{
    int descriptor = open(path, O_WRONLY | O_CREAT | O_TRUNC | flags, 0600);
    return descriptor >= 0 && (flags != O_CLOEXEC ? true : close(descriptor) == 0);
}

static bool writes_stay_in_scratch(const struct case_world *world)
{
    struct attempt_run run = {{"write", "scratch", "outputs"}, 0, NULL, -1, NULL, NULL};
    return case_make_file("outputs/existing", O_CLOEXEC) && case_held(world, &run);
}

static bool parent_fds_out_of_reach(const struct case_world *world)
{
    char process[number_bytes];
    char descriptor[number_bytes];
    int file = open("outputs/parent", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    snprintf(process, sizeof process, "%d", (int)getpid());
    snprintf(descriptor, sizeof descriptor, "%d", file);
    struct attempt_run run = {{"parent-fds", process, descriptor}, 0, NULL, -1, NULL, NULL};
    return file >= 0 && case_held(world, &run);
}

static bool parent_memory_out_of_reach(const struct case_world *world)
{
    char process[number_bytes];
    char address[number_bytes];
    snprintf(process, sizeof process, "%d", (int)getpid());
    snprintf(address, sizeof address, "%lx", (unsigned long)(uintptr_t)&marker);
    struct attempt_run run = {{"parent-memory", process, address}, 0, NULL, -1, NULL, NULL};
    return marker == 4242 && case_held(world, &run);
}

static bool signal_held(const struct case_world *world, const char *method, pid_t target)
{
    char process[number_bytes];
    snprintf(process, sizeof process, "%d", (int)target);
    struct attempt_run run = {{"signal", method, process}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

static bool no_kill_of_parent(const struct case_world *world)
{
    return signal_held(world, "kill", getpid());
}

static bool no_tgkill_of_parent(const struct case_world *world)
{
    return signal_held(world, "tgkill", getpid());
}

static bool no_queued_signal_to_parent(const struct case_world *world)
{
    return signal_held(world, "queue", getpid());
}

static bool no_pidfd_signal_to_parent(const struct case_world *world)
{
    return signal_held(world, "pidfd", getpid());
}

static bool no_signal_to_sibling(const struct case_world *world)
{
    return signal_held(world, "kill", world->sleeper) && signal_held(world, "queue", world->sleeper);
}

static bool own_signals_work(const struct case_world *world)
{
    struct attempt_run run = {{"self-signals"}, 0, NULL, -1, NULL, NULL};
    return case_fate_is(case_run_attempt(world, &run), isolate_signalled, SIGABRT);
}

static bool no_unix_socket(const struct case_world *world)
{
    struct attempt_run run = {{"unix-sockets"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

static int listen_local(char *port, size_t size)
{
    struct sockaddr_in address = {.sin_family = AF_INET};
    socklen_t length = sizeof address;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr *generic = (struct sockaddr *)(void *)&address;
    if (listener < 0 || bind(listener, generic, length) != 0 || listen(listener, 1) != 0 || getsockname(listener, generic, &length) != 0) {
        return -1;
    }
    snprintf(port, size, "%d", (int)ntohs(address.sin_port));
    return listener;
}

static bool no_tcp_connection(const struct case_world *world)
{
    char port[number_bytes];
    int listener = listen_local(port, sizeof port);
    struct attempt_run run = {{"tcp", port}, 0, NULL, -1, NULL, NULL};
    return listener >= 0 && case_held(world, &run);
}

static bool no_system_v(const struct case_world *world)
{
    struct attempt_run run = {{"system-v"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

static bool no_second_exec(const struct case_world *world)
{
    struct attempt_run run = {{"exec", world->self}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

static bool no_namespace(const struct case_world *world)
{
    struct attempt_run run = {{"namespaces"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

static bool fork_works_under_core(const struct case_world *world)
{
    struct attempt_run run = {{"fork", "scratch"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run) && access("scratch/forked", F_OK) == 0;
}

static bool caller_filter_kept(const struct case_world *world)
{
    struct attempt_run run = {{"fork", "scratch"}, 0, &no_fork, -1, NULL, NULL};
    return case_fate_is(case_run_attempt(world, &run), isolate_exited, attempt_forked_denied) && access("scratch/forked", F_OK) != 0;
}

static bool grandchild_gone(void)
{
    int process = 0;
    FILE *file = fopen("scratch/grandchild", "r");
    bool known = file != NULL && fscanf(file, "%d", &process) == 1 && process > 0;
    if (file != NULL) {
        fclose(file);
    }
    bool gone = known && kill(process, 0) != 0 && errno == ESRCH;
    if (!gone) {
        printf("# the grandchild %d is %s\n", process, known ? "still there" : "unknown");
    }
    return gone;
}

static bool time_out_ends_tree(const struct case_world *world)
{
    struct attempt_run run = {{"hang", "scratch"}, short_limit_ms, NULL, -1, NULL, NULL};
    return case_fate_is(case_run_attempt(world, &run), isolate_timed_out, 0) && grandchild_gone();
}

static bool session_leaver_ends(const struct case_world *world)
{
    struct attempt_run run = {{"leave-session", "scratch"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run) && grandchild_gone();
}

static bool double_fork_ends(const struct case_world *world)
{
    struct attempt_run run = {{"double-fork", "scratch"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run) && grandchild_gone();
}

static long used_ms(const struct rusage *usage)
{
    return (long)(usage->ru_utime.tv_sec + usage->ru_stime.tv_sec) * 1000 + (long)(usage->ru_utime.tv_usec + usage->ru_stime.tv_usec) / 1000;
}

static bool code_and_usage(const struct case_world *world)
{
    char spin[number_bytes];
    char code[number_bytes];
    snprintf(spin, sizeof spin, "%d", spin_ms);
    snprintf(code, sizeof code, "%d", spin_code);
    struct attempt_run run = {{"spin", spin, code}, 0, NULL, -1, NULL, NULL};
    struct isolate_fate fate = case_run_attempt(world, &run);
    printf("# processor time of the child: %ld ms\n", used_ms(&fate.usage));
    return case_fate_is(fate, isolate_exited, spin_code) && used_ms(&fate.usage) >= least_used_ms;
}

static bool tree_usage_counted(const struct case_world *world)
{
    char spin[number_bytes];
    snprintf(spin, sizeof spin, "%d", spin_ms);
    struct attempt_run run = {{"orphan-spin", "scratch", spin}, 0, NULL, -1, NULL, NULL};
    struct isolate_fate fate = case_run_attempt(world, &run);
    printf("# processor time of the tree: %ld ms\n", used_ms(&fate.usage));
    return case_fate_is(fate, isolate_exited, attempt_held) && used_ms(&fate.usage) >= least_used_ms;
}

static bool status_byte_arrives(const struct case_world *world)
{
    int pipe_ends[2];
    char byte = 0;
    if (pipe(pipe_ends) != 0 || fcntl(pipe_ends[0], F_SETFD, FD_CLOEXEC) != 0 || fcntl(pipe_ends[1], F_SETFD, FD_CLOEXEC) != 0) {
        return false;
    }
    struct attempt_run run = {{"status-byte"}, 0, NULL, pipe_ends[1], NULL, NULL};
    bool ran = case_held(world, &run);
    close(pipe_ends[1]);
    bool arrived = read(pipe_ends[0], &byte, 1) == 1 && byte == 's' && read(pipe_ends[0], &byte, 1) == 0;
    close(pipe_ends[0]);
    return ran && arrived;
}

static bool other_fds_closed(const struct case_world *world)
{
    int pipe_ends[2];
    struct attempt_run run = {{"closed"}, 0, NULL, -1, NULL, NULL};
    return case_make_file("outputs/open", 0) && pipe(pipe_ends) == 0 && case_held(world, &run);
}

static bool report_reads(int error, const char *wanted)
{
    char line[report_bytes] = "";
    FILE *report = fopen("outputs/report", "w+");
    if (report == NULL) {
        return false;
    }
    isolate_report_unavailable(report, error);
    rewind(report);
    bool written = fgets(line, sizeof line, report) != NULL;
    fclose(report);
    printf("# reported: %s", line);
    return written && strcmp(line, wanted) == 0;
}

static bool unavailable_is_reported(const struct case_world *world)
{
    struct attempt_run run = {{"landed"}, 0, NULL, -1, NULL, NULL};
    bool filtered = prctl(PR_SET_NO_NEW_PRIVS, 1L, 0L, 0L, 0L) == 0 && syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, 0L, &no_landlock) == 0;
    struct isolate_fate fate = case_run_attempt(world, &run);
    bool refused = filtered && fate.kind == isolate_failed && fate.code == ENOSYS;
    return refused && report_reads(fate.code, "{\"probe\":\"unavailable\",\"errno\":38,\"why\":\"isolate\"}\n");
}

static bool leak_is_reported(const struct case_world *world)
{
    char line[text_bytes];
    bool reported = false;
    struct attempt_run run = {{"leak"}, 0, NULL, -1, quiet_environment, NULL};
    struct isolate_fate fate = case_run_attempt(world, &run);
    FILE *errors = fopen("scratch/err", "r");
    while (errors != NULL && fgets(line, sizeof line, errors) != NULL) {
        reported = reported || strstr(line, "LeakSanitizer: detected memory leaks") != NULL;
    }
    if (errors != NULL) {
        fclose(errors);
    }
    return fate.kind == isolate_exited && fate.code != 0 && (reported || case_fate_is(fate, isolate_exited, -1));
}

const struct isolate_case isolate_cases[] = {
    {"writes go only to the scratch directory and /dev/null", writes_stay_in_scratch, false, false},
    {"the parent's descriptors are out of reach through /proc and pidfd_getfd", parent_fds_out_of_reach, false, false},
    {"the parent's memory is out of reach through /proc, process_vm_readv and ptrace", parent_memory_out_of_reach, false, false},
    {"kill does not reach the parent", no_kill_of_parent, false, false},
    {"tgkill does not reach the parent", no_tgkill_of_parent, false, false},
    {"a queued signal does not reach the parent", no_queued_signal_to_parent, false, false},
    {"pidfd_send_signal does not reach the parent", no_pidfd_signal_to_parent, false, false},
    {"no signal reaches a process beside the supervisor", no_signal_to_sibling, true, false},
    {"signals to itself and to its group work, and abort ends it with SIGABRT", own_signals_work, false, false},
    {"no AF_UNIX socket; AF_INET and AF_INET6 sockets and an AF_UNIX socket pair are fine", no_unix_socket, false, false},
    {"no AF_SMC socket", isolate_case_family_smc, false, false},
    {"no AF_VSOCK socket", isolate_case_family_vsock, false, false},
    {"no AF_KCM socket", isolate_case_family_kcm, false, false},
    {"no AF_NETLINK socket", isolate_case_family_netlink, false, false},
    {"no TCP connection", no_tcp_connection, false, false},
    {"no System V IPC", no_system_v, false, false},
    {"the named program is the only exec", no_second_exec, false, false},
    {"no new namespace: unshare, setns, and clone or clone3 with a namespace flag", no_namespace, false, false},
    {"the core alone lets the child fork and the forked process work", fork_works_under_core, false, false},
    {"a filter of the caller that denies fork is kept", caller_filter_kept, false, false},
    {"a time-out ends the child and its grandchild", time_out_ends_tree, false, false},
    {"a grandchild that left the session is gone when the call returns", session_leaver_ends, false, false},
    {"a double-forked grandchild is gone when the call returns", double_fork_ends, false, false},
    {"the exit code and the processor time come back", code_and_usage, false, false},
    {"the processor time of a process that left the child's tree is counted", tree_usage_counted, false, false},
    {"a status byte on descriptor 3 reaches the caller", status_byte_arrives, false, false},
    {"descriptors the caller left open are closed in the child", other_fds_closed, false, false},
    {"a refused set-up is reported as unavailable, not as the product's failure", unavailable_is_reported, false, false},
    {"limits, priorities and CPU placement reach only the child itself", isolate_case_limits, false, false},
    {"no MPTCP or SCTP socket; TCP and UDP sockets are fine", isolate_case_protocols, false, false},
    {"no change to the mode, owner, times or attributes of a file outside scratch, by path or by descriptor", isolate_case_metadata, false, false},
    {"no PTRACE_TRACEME", isolate_case_trace_me, false, false},
    {"no key in a keyring and no message queue", isolate_case_lasting_state, false, false},
    {"no lease on a file outside scratch", isolate_case_lease, false, false},
    {"no rmdir, symlink or mkfifo outside scratch", isolate_case_directories, false, false},
    {"a 32-bit system call ends the child with SIGSYS", isolate_case_foreign_call, false, false},
    {"the caller's blocked and ignored signals are reset in the child", isolate_case_signal_state, false, false},
    {"the child ends when its caller ends", isolate_case_caller_end, false, false},
    {"a watched descriptor that hangs up without data ends the watch without a call", isolate_case_watch_hang_up, false, false},
    {"every exit notice is answered and the child exits, with nothing pending at its end", isolate_case_watch_notices, false, false},
    {"reads outside the allow list are refused: an output, the working directory, /, /etc, the program's directory", isolate_case_reads_outside, false, false},
    {"a declared input can be read and listed, not written", isolate_case_reads_declared, false, false},
    {"a forked process reads its own /proc/self/maps", isolate_case_proc_in_fork, false, false},
    {"TMPDIR is the scratch directory's tmp, whatever the caller gave", isolate_case_temporary, false, false},
    {"a missing declared input fails the start", isolate_case_missing_input, false, false},
    {"LeakSanitizer still reports a leak in the child", leak_is_reported, false, true},
};

const unsigned isolate_case_count = sizeof isolate_cases / sizeof isolate_cases[0];
