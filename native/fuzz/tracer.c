#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include <linux/ptrace.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

long syscall(long number, ...);
int signalfd(int descriptor, const sigset_t *mask, int flags);

enum {
    tracee_capacity = 256,
    path_bytes = 64,
    line_bytes = 512,
    all_waits = 0x40000000,
    tick_us = 100000,
    spin_us = 200,
    follow_us = 50000,
    microseconds = 1000000,
    nanoseconds_per_microsecond = 1000,
    microseconds_per_millisecond = 1000,
    reap_grace_ms = 30000
};

static const long trace_options = PTRACE_O_TRACEEXEC | PTRACE_O_TRACEFORK | PTRACE_O_TRACEVFORK | PTRACE_O_TRACECLONE |
                                  PTRACE_O_TRACEEXIT | PTRACE_O_EXITKILL;

struct tracee {
    pid_t thread;
    pid_t process;
    bool running;
    bool waiting;
    bool stepping;
    bool based;
    int status;
    unsigned long step_from;
};

struct tracer {
    const struct fuzz_trace_hooks *hooks;
    struct tracee tracees[tracee_capacity];
    size_t count;
    pid_t main;
    pid_t child;
    int signals;
    bool failed;
    bool released;
    long ends_ms;
    bool timed_out;
};

static char status_line[line_bytes];

static long tracing(long request, pid_t thread, long address, long data)
{
    return syscall(__NR_ptrace, request, (long)thread, address, data);
}

static void tracee_add(struct tracer *tracer, pid_t thread, pid_t process)
{
    if (tracer->count < tracee_capacity) {
        tracer->tracees[tracer->count++] = (struct tracee){thread, process, true, false, false, false, 0, 0};
    } else {
        tracer->failed = true;
    }
}

static void tracee_remove(struct tracer *tracer, size_t index)
{
    tracer->tracees[index] = tracer->tracees[--tracer->count];
}

static pid_t process_of(pid_t thread)
{
    char path[path_bytes];
    long group = thread;
    snprintf(path, sizeof path, "/proc/%d/status", (int)thread);
    FILE *status = fopen(path, "re");
    while (status != NULL && fgets(status_line, sizeof status_line, status) != NULL) {
        if (strncmp(status_line, "Tgid:", 5) == 0) {
            group = strtol(status_line + 5, NULL, 10);
        }
    }
    if (status != NULL) {
        fclose(status);
    }
    return (pid_t)group;
}

static void resume(struct tracer *tracer, size_t index, int signal)
{
    struct tracee *tracee = &tracer->tracees[index];
    long request = tracee->stepping ? PTRACE_SINGLESTEP : PTRACE_CONT;
    tracee->running = tracing(request, tracee->thread, 0, signal) == 0;
}

static bool mask_full(pid_t thread)
{
    unsigned long mask = 0;
    unsigned long kept = (1UL << (SIGKILL - 1)) | (1UL << (SIGSTOP - 1));
    return tracing(PTRACE_GETSIGMASK, thread, sizeof mask, (long)&mask) == 0 && (mask | kept) == ~0UL;
}

static bool registers_hold(pid_t thread, const struct user_regs_struct *wanted)
{
    static struct user_regs_struct now;
    bool read = tracing(PTRACE_GETREGS, thread, 0, (long)&now) == 0;
    return read && now.rip == wanted->rip && now.orig_rax == wanted->orig_rax && now.rsp == wanted->rsp;
}

static bool part_thread(struct tracer *tracer, const struct tracee *tracee, bool trapped)
{
    static struct user_regs_struct registers;
    unsigned long blocked = ~0UL;
    bool masked = tracing(PTRACE_SETSIGMASK, tracee->thread, sizeof blocked, (long)&blocked) == 0 && mask_full(tracee->thread);
    if (trapped) {
        return masked;
    }
    if (tracing(PTRACE_GETREGS, tracee->thread, 0, (long)&registers) != 0) {
        return false;
    }
    tracer->hooks->parting(tracer->hooks->context, tracee->thread, &registers);
    bool set = tracing(PTRACE_SETREGS, tracee->thread, 0, (long)&registers) == 0;
    return masked && set && registers_hold(tracee->thread, &registers);
}

static int pending_signal(struct tracer *tracer, const struct tracee *tracee)
{
    static struct user_regs_struct registers;
    int signal = WIFSTOPPED(tracee->status) && (tracee->status >> 16) == 0 ? WSTOPSIG(tracee->status) : 0;
    if (signal == SIGTRAP && !tracee->stepping && tracing(PTRACE_GETREGS, tracee->thread, 0, (long)&registers) == 0) {
        enum fuzz_trap action = tracer->hooks->trapped(tracer->hooks->context, tracee->thread, &registers);
        signal = action == fuzz_trap_foreign ? SIGTRAP : 0;
        tracing(PTRACE_SETREGS, tracee->thread, 0, (long)&registers);
    }
    return signal == SIGTRAP && tracee->stepping ? 0 : signal;
}

static bool detach_stopped(struct tracer *tracer, struct tracee *tracee, bool trapped)
{
    int signal = pending_signal(tracer, tracee);
    bool parted = true;
    if (tracee->process == tracer->main) {
        signal = 0;
        parted = part_thread(tracer, tracee, trapped);
    }
    return tracing(PTRACE_DETACH, tracee->thread, 0, signal) == 0 && parted;
}

static bool stop_one(struct tracee *tracee)
{
    if (!tracee->running) {
        return true;
    }
    if (tracing(PTRACE_INTERRUPT, tracee->thread, 0, 0) != 0) {
        return errno == ESRCH;
    }
    tracee->running = false;
    return waitpid(tracee->thread, &tracee->status, all_waits) == tracee->thread;
}

static bool trapped_released(struct tracer *tracer, const struct tracee *tracee)
{
    static struct user_regs_struct registers;
    if (tracing(PTRACE_GETREGS, tracee->thread, 0, (long)&registers) != 0) {
        return false;
    }
    tracer->hooks->releasing(tracer->hooks->context, tracee->thread, &registers);
    return tracing(PTRACE_SETREGS, tracee->thread, 0, (long)&registers) == 0;
}

static bool others_parted(struct tracer *tracer, size_t trapped, bool stopping)
{
    bool held = true;
    for (size_t i = 0; i < tracer->count; i++) {
        struct tracee *tracee = &tracer->tracees[i];
        bool ended = !stopping && (WIFEXITED(tracee->status) || WIFSIGNALED(tracee->status));
        bool done = i == trapped || ended || (stopping ? stop_one(tracee) : detach_stopped(tracer, tracee, false));
        held = held && (done || tracee->process != tracer->main);
    }
    return held;
}

static void release_all(struct tracer *tracer, size_t trapped)
{
    struct tracee *tracee = &tracer->tracees[trapped];
    tracer->released = true;
    bool held = others_parted(tracer, trapped, true) && trapped_released(tracer, tracee);
    held = others_parted(tracer, trapped, false) && held;
    if (!held) {
        kill(tracer->main, SIGKILL);
    }
    tracee->status = 0;
    tracee->stepping = false;
    detach_stopped(tracer, tracee, true);
    tracer->count = 0;
}

static void begin_step(struct tracer *tracer, size_t index, const struct user_regs_struct *registers)
{
    struct tracee *tracee = &tracer->tracees[index];
    tracee->stepping = true;
    tracee->step_from = (unsigned long)registers->rip;
    resume(tracer, index, 0);
}

static bool trap_registers(struct tracer *tracer, size_t index, struct user_regs_struct *registers)
{
    pid_t thread = tracer->tracees[index].thread;
    if (tracing(PTRACE_GETREGS, thread, 0, (long)registers) != 0) {
        return false;
    }
    if (tracer->tracees[index].process == tracer->main) {
        tracer->hooks->seen(tracer->hooks->context, thread, (unsigned long)registers->fs_base);
    }
    return true;
}

static void on_trap(struct tracer *tracer, size_t index)
{
    static struct user_regs_struct registers;
    pid_t thread = tracer->tracees[index].thread;
    if (!trap_registers(tracer, index, &registers)) {
        resume(tracer, index, SIGTRAP);
        return;
    }
    enum fuzz_trap action = tracer->hooks->trapped(tracer->hooks->context, thread, &registers);
    if (action == fuzz_trap_foreign) {
        resume(tracer, index, SIGTRAP);
        return;
    }
    tracer->failed = tracing(PTRACE_SETREGS, thread, 0, (long)&registers) != 0 || tracer->failed;
    if (action == fuzz_trap_step) {
        begin_step(tracer, index, &registers);
    } else if (action == fuzz_trap_release) {
        release_all(tracer, index);
    } else {
        resume(tracer, index, 0);
    }
}

static void on_stepped(struct tracer *tracer, size_t index, int signal)
{
    struct user_regs_struct registers;
    struct tracee *tracee = &tracer->tracees[index];
    tracee->stepping = false;
    if (tracing(PTRACE_GETREGS, tracee->thread, 0, (long)&registers) != 0) {
        tracer->failed = true;
        resume(tracer, index, signal == SIGTRAP ? 0 : signal);
        return;
    }
    bool executed = signal == SIGTRAP || (unsigned long)registers.rip != tracee->step_from;
    tracer->hooks->stepped(tracer->hooks->context, tracee->thread, &registers, executed);
    resume(tracer, index, signal == SIGTRAP ? 0 : signal);
}

static void on_new_tracee(struct tracer *tracer, size_t index)
{
    unsigned long message = 0;
    if (tracing(PTRACE_GETEVENTMSG, tracer->tracees[index].thread, 0, (long)&message) == 0 && message != 0) {
        tracee_add(tracer, (pid_t)message, process_of((pid_t)message));
    }
    resume(tracer, index, 0);
}

static void on_exit_event(struct tracer *tracer, size_t index)
{
    if (tracer->tracees[index].thread != tracer->main) {
        tracer->hooks->gone(tracer->hooks->context, tracer->tracees[index].thread);
        resume(tracer, index, 0);
        return;
    }
    tracing(PTRACE_DETACH, tracer->main, 0, 0);
    tracee_remove(tracer, index);
}

static void on_event(struct tracer *tracer, size_t index, int event)
{
    if (event == PTRACE_EVENT_EXEC) {
        bool placed = tracer->tracees[index].thread == tracer->main && tracer->hooks->placed(tracer->hooks->context, tracer->main);
        tracer->failed = !placed || tracer->failed;
        resume(tracer, index, 0);
    } else if (event == PTRACE_EVENT_FORK || event == PTRACE_EVENT_VFORK || event == PTRACE_EVENT_CLONE) {
        on_new_tracee(tracer, index);
    } else if (event == PTRACE_EVENT_EXIT) {
        on_exit_event(tracer, index);
    } else {
        resume(tracer, index, 0);
    }
}

static void note_base(struct tracer *tracer, size_t index)
{
    struct tracee *tracee = &tracer->tracees[index];
    static struct user_regs_struct registers;
    tracee->based = true;
    if (tracee->process == tracer->main && tracing(PTRACE_GETREGS, tracee->thread, 0, (long)&registers) == 0) {
        tracer->hooks->seen(tracer->hooks->context, tracee->thread, (unsigned long)registers.fs_base);
    }
}

static void on_status(struct tracer *tracer, size_t index, int status)
{
    tracer->tracees[index].running = false;
    if (WIFEXITED(status) || WIFSIGNALED(status)) {
        tracer->hooks->gone(tracer->hooks->context, tracer->tracees[index].thread);
        tracee_remove(tracer, index);
        return;
    }
    if (!tracer->tracees[index].based) {
        note_base(tracer, index);
    }
    int event = (status >> 16) & 0xff;
    int signal = WSTOPSIG(status);
    if (event != 0) {
        on_event(tracer, index, event);
    } else if (tracer->tracees[index].stepping) {
        on_stepped(tracer, index, signal);
    } else if (signal == SIGTRAP) {
        on_trap(tracer, index);
    } else {
        resume(tracer, index, signal);
    }
}

static bool handle_waiting(struct tracer *tracer)
{
    for (size_t i = 0; i < tracer->count; i++) {
        if (tracer->tracees[i].waiting) {
            tracer->tracees[i].waiting = false;
            on_status(tracer, i, tracer->tracees[i].status);
            return true;
        }
    }
    return false;
}

static bool step_one(struct tracer *tracer, size_t index)
{
    siginfo_t info;
    int status = 0;
    pid_t thread = tracer->tracees[index].thread;
    memset(&info, 0, sizeof info);
    if (waitid(P_PID, (id_t)thread, &info, WEXITED | WSTOPPED | WNOHANG | WNOWAIT | all_waits) != 0 || info.si_pid == 0) {
        return false;
    }
    bool ended = info.si_code == CLD_EXITED || info.si_code == CLD_KILLED || info.si_code == CLD_DUMPED;
    if (thread == tracer->main && ended) {
        tracee_remove(tracer, index);
        return true;
    }
    if (waitpid(thread, &status, all_waits) == thread) {
        on_status(tracer, index, status);
    }
    return true;
}

static bool drained_tick(int signals)
{
    struct signalfd_siginfo drained;
    bool ticked = false;
    while (read(signals, &drained, sizeof drained) == (ssize_t)sizeof drained) {
        ticked = ticked || drained.ssi_signo == SIGALRM;
    }
    return ticked;
}

static long clock_us(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * microseconds + time.tv_nsec / nanoseconds_per_microsecond;
}

static bool moved_once(struct tracer *tracer)
{
    bool moved = handle_waiting(tracer);
    for (size_t i = 0; i < tracer->count && !moved && !tracer->released; i++) {
        moved = step_one(tracer, i);
    }
    return moved;
}

static void follow(struct tracer *tracer)
{
    long started = clock_us();
    long quiet_until = started + spin_us;
    for (long now = started; !tracer->released && now < quiet_until && now - started < follow_us; now = clock_us()) {
        if (moved_once(tracer)) {
            quiet_until = clock_us() + spin_us;
        }
    }
}

static bool tracer_ready(void *context, pid_t child)
{
    struct tracer *tracer = context;
    bool ticked = drained_tick(tracer->signals);
    follow(tracer);
    bool late = clock_us() / microseconds_per_millisecond >= tracer->ends_ms;
    tracer->timed_out = tracer->timed_out || late;
    if (late || (ticked && tracer->hooks->ticked != NULL && !tracer->hooks->ticked(tracer->hooks->context, child))) {
        kill(-child, SIGKILL);
        kill(child, SIGKILL);
    }
    return true;
}

static int child_signals(sigset_t *before)
{
    sigset_t watched;
    sigemptyset(&watched);
    sigaddset(&watched, SIGCHLD);
    sigaddset(&watched, SIGALRM);
    if (sigprocmask(SIG_BLOCK, &watched, before) != 0) {
        return -1;
    }
    return signalfd(-1, &watched, SFD_CLOEXEC | SFD_NONBLOCK);
}

static void ticking(bool active)
{
    struct itimerval timer = {{0, active ? tick_us : 0}, {0, active ? tick_us : 0}};
    setitimer(ITIMER_REAL, &timer, NULL);
}

struct trace_frame {
    struct isolate_child child;
    struct isolate_plan plan;
    sigset_t before;
};

static bool traced_run(const struct fuzz_setup *setup, struct tracer *tracer, struct trace_frame *frame, struct fuzz_outcome *outcome)
{
    if (!isolate_start(&frame->plan, &frame->child)) {
        outcome->error = frame->child.error;
        return false;
    }
    tracer->main = frame->child.pid;
    tracer->child = frame->child.pid;
    tracee_add(tracer, frame->child.pid, frame->child.pid);
    bool seized = tracing(PTRACE_SEIZE, frame->child.pid, 0, trace_options) == 0;
    if (!isolate_go(&frame->child)) {
        outcome->error = frame->child.error;
        return false;
    }
    struct isolate_watch watch = {tracer->signals, tracer_ready, tracer};
    ticking(true);
    tracer->ends_ms = setup->deadline_ms;
    outcome->fate = isolate_finish(&frame->child, fuzz_left_ms(setup) + reap_grace_ms, &watch);
    outcome->fate.kind = tracer->timed_out && outcome->fate.kind != isolate_failed ? isolate_timed_out : outcome->fate.kind;
    outcome->error = frame->child.error;
    return seized && outcome->fate.kind != isolate_failed;
}

bool fuzz_traced_run(const struct fuzz_setup *setup, const char *const *arguments, const struct fuzz_trace_hooks *hooks, struct fuzz_outcome *outcome)
{
    static struct tracer tracer;
    static struct trace_frame frame;
    memset(&tracer, 0, sizeof tracer);
    memset(&frame, 0, sizeof frame);
    memset(outcome, 0, sizeof *outcome);
    tracer.hooks = hooks;
    tracer.signals = child_signals(&frame.before);
    frame.plan = (struct isolate_plan){arguments, setup->environment, setup->scratch, {setup->output_fd, setup->raw_fd, -1}, NULL, true, setup->readable};
    bool ran = tracer.signals >= 0 && traced_run(setup, &tracer, &frame, outcome);
    ticking(false);
    if (tracer.signals >= 0) {
        drained_tick(tracer.signals);
        close(tracer.signals);
    }
    sigprocmask(SIG_SETMASK, &frame.before, NULL);
    return ran && !tracer.failed;
}
