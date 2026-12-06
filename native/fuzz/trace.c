#define _POSIX_C_SOURCE 200809L

#include "growth.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/ptrace.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

long syscall(long number, ...);
int signalfd(int descriptor, const sigset_t *mask, int flags);

enum { tracee_capacity = 256, path_bytes = 64, line_bytes = 512, trap_byte = 0xcc, all_waits = 0x40000000 };

static const long trace_options = PTRACE_O_TRACEEXEC | PTRACE_O_TRACEFORK | PTRACE_O_TRACEVFORK | PTRACE_O_TRACECLONE |
                                  PTRACE_O_TRACEEXIT | PTRACE_O_EXITKILL;

struct tracee {
    pid_t thread;
    pid_t process;
    bool running;
    bool waiting;
    int status;
};

struct trace {
    const struct fuzz_setup *setup;
    const struct fuzz_blocks *blocks;
    struct fuzz_hits *hits;
    unsigned char *original;
    unsigned long base;
    struct tracee tracees[tracee_capacity];
    size_t count;
    pid_t main;
    int signals;
    bool failed;
};

static long tracing(long request, pid_t thread, long address, long data)
{
    return syscall(__NR_ptrace, request, (long)thread, address, data);
}

static bool memory_access(pid_t thread, unsigned long address, unsigned char *byte, bool writing)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "/proc/%d/mem", (int)thread);
    int memory = open(path, (writing ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    ssize_t moved = memory < 0 ? -1 : writing ? pwrite(memory, byte, 1, (off_t)address) : pread(memory, byte, 1, (off_t)address);
    if (memory >= 0) {
        close(memory);
    }
    return moved == 1;
}

static void tracee_add(struct trace *trace, pid_t thread, pid_t process)
{
    if (trace->count < tracee_capacity) {
        trace->tracees[trace->count++] = (struct tracee){thread, process, true, false, 0};
    } else {
        trace->failed = true;
    }
}

static void tracee_remove(struct trace *trace, size_t index)
{
    trace->tracees[index] = trace->tracees[--trace->count];
}

static char status_line[line_bytes];
static char maps_line[line_bytes];
static char mapped_name[line_bytes];

static pid_t process_of(pid_t thread)
{
    char path[path_bytes];
    char *line = status_line;
    long group = thread;
    snprintf(path, sizeof path, "/proc/%d/status", (int)thread);
    FILE *status = fopen(path, "r");
    while (status != NULL && fgets(line, line_bytes, status) != NULL) {
        if (strncmp(line, "Tgid:", 5) == 0) {
            group = strtol(line + 5, NULL, 10);
        }
    }
    if (status != NULL) {
        fclose(status);
    }
    return (pid_t)group;
}

static unsigned long mapped_start(pid_t process, const char *binary)
{
    char path[path_bytes];
    char *line = maps_line;
    char *name = mapped_name;
    unsigned long start = 0;
    unsigned long offset = 1;
    snprintf(path, sizeof path, "/proc/%d/maps", (int)process);
    FILE *maps = fopen(path, "r");
    while (maps != NULL && fgets(line, line_bytes, maps) != NULL) {
        unsigned long first = 0;
        unsigned long place = 1;
        bool parsed = sscanf(line, "%lx-%*x %*s %lx %*s %*s %511s", &first, &place, name) == 3;
        if (parsed && place == 0 && offset != 0 && strcmp(name, binary) == 0) {
            start = first;
            offset = 0;
        }
    }
    if (maps != NULL) {
        fclose(maps);
    }
    return start;
}

static bool plant(struct trace *trace)
{
    unsigned long start = mapped_start(trace->main, trace->setup->binary_real);
    const unsigned char trap = trap_byte;
    trace->base = start - trace->blocks->load_floor;
    trace->original = arena_allocate(trace->setup->arena, trace->blocks->count + 1);
    for (size_t i = 0; i < trace->blocks->count && start != 0; i++) {
        unsigned long address = trace->base + trace->blocks->addresses[i];
        unsigned char copy = trap;
        if (!memory_access(trace->main, address, &trace->original[i], false) || !memory_access(trace->main, address, &copy, true)) {
            return false;
        }
    }
    return start != 0;
}

static void resume(struct trace *trace, size_t index, int signal)
{
    trace->tracees[index].running = tracing(PTRACE_CONT, trace->tracees[index].thread, 0, signal) == 0;
}

static void stop_siblings(struct trace *trace, size_t index)
{
    for (size_t i = 0; i < trace->count; i++) {
        struct tracee *sibling = &trace->tracees[i];
        if (i == index || sibling->process != trace->tracees[index].process || !sibling->running) {
            continue;
        }
        if (tracing(PTRACE_INTERRUPT, sibling->thread, 0, 0) == 0 && waitpid(sibling->thread, &sibling->status, all_waits) == sibling->thread) {
            sibling->running = false;
            sibling->waiting = true;
        }
    }
}

static bool on_trap(struct trace *trace, size_t index)
{
    struct user_regs_struct registers;
    struct tracee *trapped = &trace->tracees[index];
    if (tracing(PTRACE_GETREGS, trapped->thread, 0, (long)&registers) != 0) {
        return false;
    }
    unsigned long address = (unsigned long)registers.rip - 1;
    size_t block = fuzz_blocks_index(trace->blocks, address - trace->base);
    if (block == trace->blocks->count) {
        return false;
    }
    stop_siblings(trace, index);
    trace->failed = !memory_access(trapped->thread, address, &trace->original[block], true) || trace->failed;
    trace->hits->reached[block] = 1;
    registers.rip = address;
    trace->failed = tracing(PTRACE_SETREGS, trapped->thread, 0, (long)&registers) != 0 || trace->failed;
    resume(trace, index, 0);
    return true;
}

static void on_new_tracee(struct trace *trace, size_t index)
{
    unsigned long message = 0;
    if (tracing(PTRACE_GETEVENTMSG, trace->tracees[index].thread, 0, (long)&message) == 0 && message != 0) {
        tracee_add(trace, (pid_t)message, process_of((pid_t)message));
    }
    resume(trace, index, 0);
}

static void on_exit_event(struct trace *trace, size_t index)
{
    if (trace->tracees[index].thread != trace->main) {
        resume(trace, index, 0);
        return;
    }
    tracing(PTRACE_DETACH, trace->main, 0, 0);
    tracee_remove(trace, index);
}

static bool new_tracee_event(int event)
{
    return event == PTRACE_EVENT_FORK || event == PTRACE_EVENT_VFORK || event == PTRACE_EVENT_CLONE;
}

static void on_stop(struct trace *trace, size_t index, int status)
{
    int event = (status >> 16) & 0xff;
    int signal = WSTOPSIG(status);
    if (event == PTRACE_EVENT_EXEC) {
        trace->failed = trace->tracees[index].thread != trace->main || !plant(trace) || trace->failed;
        resume(trace, index, 0);
    } else if (new_tracee_event(event)) {
        on_new_tracee(trace, index);
    } else if (event == PTRACE_EVENT_EXIT) {
        on_exit_event(trace, index);
    } else if (event != 0) {
        resume(trace, index, 0);
    } else if (signal != SIGTRAP || !on_trap(trace, index)) {
        resume(trace, index, signal);
    }
}

static void on_status(struct trace *trace, size_t index, int status)
{
    trace->tracees[index].running = false;
    if (WIFEXITED(status) || WIFSIGNALED(status)) {
        tracee_remove(trace, index);
        return;
    }
    on_stop(trace, index, status);
}

static bool handle_waiting(struct trace *trace)
{
    for (size_t i = 0; i < trace->count; i++) {
        if (trace->tracees[i].waiting) {
            trace->tracees[i].waiting = false;
            on_status(trace, i, trace->tracees[i].status);
            return true;
        }
    }
    return false;
}

static bool step(struct trace *trace, size_t index)
{
    siginfo_t info;
    int status = 0;
    pid_t thread = trace->tracees[index].thread;
    memset(&info, 0, sizeof info);
    if (waitid(P_PID, (id_t)thread, &info, WEXITED | WSTOPPED | WNOHANG | WNOWAIT | all_waits) != 0 || info.si_pid == 0) {
        return false;
    }
    bool ended = info.si_code == CLD_EXITED || info.si_code == CLD_KILLED || info.si_code == CLD_DUMPED;
    if (thread == trace->main && ended) {
        tracee_remove(trace, index);
        return true;
    }
    if (waitpid(thread, &status, all_waits) == thread) {
        on_status(trace, index, status);
    }
    return true;
}

static bool trace_ready(void *context, pid_t child)
{
    struct trace *trace = context;
    struct signalfd_siginfo drained;
    (void)child;
    while (read(trace->signals, &drained, sizeof drained) == (ssize_t)sizeof drained) {
        continue;
    }
    bool moved = true;
    while (moved) {
        moved = handle_waiting(trace);
        for (size_t i = 0; i < trace->count && !moved; i++) {
            moved = step(trace, i);
        }
    }
    return true;
}

static int child_signals(sigset_t *before)
{
    sigset_t child_ended;
    sigemptyset(&child_ended);
    sigaddset(&child_ended, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &child_ended, before) != 0) {
        return -1;
    }
    return signalfd(-1, &child_ended, SFD_CLOEXEC | SFD_NONBLOCK);
}

struct trace_frame {
    struct isolate_child child;
    struct isolate_plan plan;
    sigset_t before;
};

static bool traced_run(struct trace *trace, struct trace_frame *frame)
{
    if (!isolate_start(&frame->plan, &frame->child)) {
        return false;
    }
    trace->main = frame->child.pid;
    tracee_add(trace, frame->child.pid, frame->child.pid);
    bool seized = tracing(PTRACE_SEIZE, frame->child.pid, 0, trace_options) == 0;
    if (!isolate_go(&frame->child)) {
        return false;
    }
    struct isolate_watch watch = {trace->signals, trace_ready, trace};
    struct isolate_fate fate = isolate_finish(&frame->child, fuzz_left_ms(trace->setup), &watch);
    return seized && fate.kind != isolate_failed && fate.kind != isolate_timed_out;
}

bool fuzz_trace_run(const struct fuzz_setup *setup, const char *const *arguments, const struct fuzz_blocks *blocks, struct fuzz_hits *hits)
{
    static struct trace trace;
    static struct trace_frame frame;
    memset(&trace, 0, sizeof trace);
    memset(&frame, 0, sizeof frame);
    trace.setup = setup;
    trace.blocks = blocks;
    trace.hits = hits;
    trace.signals = child_signals(&frame.before);
    frame.plan = (struct isolate_plan){arguments, setup->environment, setup->scratch, {setup->output_fd, setup->raw_fd, -1}, NULL, true, setup->readable};
    bool ran = trace.signals >= 0 && traced_run(&trace, &frame);
    if (trace.signals >= 0) {
        close(trace.signals);
    }
    sigprocmask(SIG_SETMASK, &frame.before, NULL);
    return ran && !trace.failed;
}
