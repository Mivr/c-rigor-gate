#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <string.h>
#include <sys/personality.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

long syscall(long number, ...);
extern char **environ;

enum { held_floor = 64, channel_slot = 4, first_closed = 5, setup_failed = 127, last_descriptor = 0x7fffffff, signal_limit = 65 };

struct held_descriptors {
    int null;
    int channel;
    int output[isolate_child_fd_count];
};

_Noreturn static void give_up(int channel)
{
    isolate_channel_send(channel, errno, -1);
    _exit(setup_failed);
}

static int hold(int source)
{
    return source < 0 ? -1 : fcntl(source, F_DUPFD_CLOEXEC, held_floor);
}

static bool hold_all(const struct isolate_plan *plan, int channel, struct held_descriptors *held)
{
    int null = open("/dev/null", O_RDWR | O_CLOEXEC);
    held->null = hold(null);
    held->channel = hold(channel);
    bool complete = null >= 0 && held->null >= 0 && held->channel >= 0;
    for (int i = 0; i < isolate_child_fd_count; i++) {
        held->output[i] = hold(plan->child_fds[i]);
        complete = complete && (plan->child_fds[i] < 0 || held->output[i] >= 0);
    }
    return complete;
}

static bool place(int source, int target)
{
    return source < 0 ? close(target) == 0 || errno == EBADF : dup2(source, target) == target;
}

static bool place_all(const struct held_descriptors *held)
{
    bool placed = place(held->null, STDIN_FILENO);
    placed = placed && place(held->output[0] < 0 ? held->null : held->output[0], STDOUT_FILENO);
    placed = placed && place(held->output[1] < 0 ? held->null : held->output[1], STDERR_FILENO);
    placed = placed && place(held->output[2], STDERR_FILENO + 1);
    placed = placed && place(held->channel, channel_slot) && fcntl(channel_slot, F_SETFD, FD_CLOEXEC) == 0;
    return placed && isolate_call(__NR_close_range, first_closed, last_descriptor, 0L) == 0;
}

static int arrange_descriptors(const struct isolate_plan *plan, int channel)
{
    struct held_descriptors held;
    if (!hold_all(plan, channel, &held) || !place_all(&held)) {
        give_up(channel);
    }
    return channel_slot;
}

static bool random_secret(uint64_t *secret)
{
    size_t size = isolate_secret_words * sizeof(uint64_t);
    return isolate_call(__NR_getrandom, (long)secret, (long)size, 0L) == (long)size;
}

_Noreturn static void install_and_exec(const struct isolate_plan *plan, int channel)
{
    uint64_t secret[isolate_secret_words];
    if (!random_secret(secret) || !isolate_filter_install(getpid(), secret)) {
        give_up(channel);
    }
    long listener = -1;
    if (plan->filter != NULL) {
        listener = isolate_call(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER, (long)plan->filter);
    }
    if ((plan->filter != NULL && listener < 0) || !isolate_channel_send(channel, 0, (int)listener)) {
        give_up(channel);
    }
    if (listener >= 0) {
        close((int)listener);
    }
    char *const *environment = plan->environment != NULL ? plan->environment : environ;
    syscall(__NR_execve, plan->arguments[0], plan->arguments, environment, secret[0], secret[1], secret[2]);
    give_up(channel);
}

static sigset_t no_signals;
static struct sigaction default_action;
static struct sigaction current_action;

static bool reset_signals(void)
{
    sigset_t *none = &no_signals;
    struct sigaction *fallback = &default_action;
    memset(fallback, 0, sizeof *fallback);
    fallback->sa_handler = SIG_DFL;
    bool reset = sigemptyset(none) == 0 && sigprocmask(SIG_SETMASK, none, NULL) == 0;
    for (int number = 1; number < signal_limit; number++) {
        if (sigaction(number, NULL, &current_action) == 0 && current_action.sa_handler == SIG_IGN) {
            reset = sigaction(number, fallback, NULL) == 0 && reset;
        }
    }
    return reset;
}

_Noreturn void isolate_child_run(const struct isolate_plan *plan, int channel, pid_t parent)
{
    char byte = 0;
    if (!reset_signals()) {
        give_up(channel);
    }
    if (setsid() < 0 || prctl(PR_SET_PDEATHSIG, SIGKILL, 0L, 0L, 0L) != 0 || getppid() != parent) {
        give_up(channel);
    }
    channel = arrange_descriptors(plan, channel);
    if (plan->fixed_layout && personality(ADDR_NO_RANDOMIZE) < 0) {
        give_up(channel);
    }
    if (!isolate_landlock_restrict(plan->scratch) || !isolate_channel_send(channel, 0, -1)) {
        give_up(channel);
    }
    if (read(channel, &byte, 1) != 1) {
        _exit(setup_failed);
    }
    install_and_exec(plan, channel);
}
