#define _POSIX_C_SOURCE 200809L

#include "timed_process.h"

#include "file_io.h"
#include "process.h"
#include "process_tree.h"
#include "waits.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/personality.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static const double nanoseconds = 1e9;
static const double starved_factor = 10;
static const double processor_factor = 2;
static const char waits_variable[] = "CTEST_WAITS_FILE";
static const double recheck_seconds = 0.25;

static double now(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / nanoseconds;
}

static struct timespec duration(double seconds)
{
    double positive = seconds > 0 ? seconds : 0;
    time_t whole = (time_t)positive;
    return (struct timespec){whole, (long)((positive - (double)whole) * nanoseconds)};
}

static bool redirect(void)
{
    int null = open("/dev/null", O_RDWR);
    bool redirected = dup2(null, STDIN_FILENO) >= 0 && dup2(null, STDOUT_FILENO) >= 0 && dup2(null, STDERR_FILENO) >= 0;
    if (null > STDERR_FILENO) {
        close(null);
    }
    return redirected;
}

static bool fixed_layout(void)
{
    int current = personality(0xffffffffUL);
    return current >= 0 && personality((unsigned long)current | ADDR_NO_RANDOMIZE) >= 0;
}

static void become(const char *const *arguments, const sigset_t *mask, int pipe_end)
{
    union {
        const char *const *read_only;
        char *const *writable;
    } words = {arguments};
    int report = fcntl(pipe_end, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    setsid();
    if (fixed_layout() && redirect() && sigprocmask(SIG_SETMASK, mask, NULL) == 0) {
        execve(arguments[0], words.writable, environ);
    }
    int problem = errno;
    bool told = write(report, &problem, sizeof problem) == (ssize_t)sizeof problem;
    _exit(told ? EXIT_FAILURE : EXIT_FAILURE + 1);
}

static int start(const char *const *arguments, const sigset_t *mask, pid_t *process)
{
    int report[2];
    process_prepare_spawn();
    if (pipe(report) != 0) {
        return errno;
    }
    fcntl(report[1], F_SETFD, FD_CLOEXEC);
    *process = fork();
    if (*process == 0) {
        close(report[0]);
        become(arguments, mask, report[1]);
    }
    int problem = *process < 0 ? errno : 0;
    close(report[1]);
    if (*process > 0 && read(report[0], &problem, sizeof problem) > 0) {
        waitpid(*process, NULL, 0);
    }
    close(report[0]);
    return problem;
}

static bool has_ended(pid_t process, int *status)
{
    pid_t ended = waitpid(process, status, WNOHANG);
    return ended == process || (ended < 0 && errno == ECHILD);
}

static double own_time(pid_t process, const struct timed_process *timed, double elapsed, double *waited)
{
    *waited = process_tree_waited(process, timed->waits);
    double busy = process_tree_processor() / processor_factor;
    return elapsed - *waited > busy ? elapsed - *waited : busy;
}

static bool past_limit(pid_t process, struct timed_process *timed, double elapsed, double *allowance)
{
    timed->blind = !ctest_waits_available();
    double waited = 0;
    if (timed->blind || own_time(process, timed, elapsed, &waited) >= timed->limit) {
        timed->starved = timed->blind;
        return true;
    }
    *allowance = waited + recheck_seconds;
    timed->starved = elapsed >= timed->limit * starved_factor;
    return timed->starved;
}

static void stop_tree(pid_t process, struct timed_process *timed, int *status)
{
    timed->timed_out = true;
    process_tree_kill(process);
    waitpid(process, status, 0);
}

static void wait_until(pid_t process, const sigset_t *child, struct timed_process *timed)
{
    double started = now();
    double allowance = 0;
    int status = 0;
    while (!has_ended(process, &status)) {
        double elapsed = now() - started;
        double left = timed->limit + allowance - elapsed;
        if (left <= 0 && past_limit(process, timed, elapsed, &allowance)) {
            stop_tree(process, timed, &status);
            break;
        }
        struct timespec longest = duration(left > 0 ? left : recheck_seconds);
        sigtimedwait(child, NULL, &longest);
    }
    timed->wall = now() - started;
    process_tree_end(process);
    timed->status = WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status);
}

static int start_with_waits(const char *const *arguments, const sigset_t *mask, pid_t *child, const char *waits)
{
    if (waits != NULL) {
        setenv(waits_variable, waits, 1);
    }
    int problem = start(arguments, mask, child);
    unsetenv(waits_variable);
    return problem;
}

bool timed_process_run(struct work work, const char *const *arguments, struct timed_process *process)
{
    sigset_t ended;
    sigset_t before;
    sigemptyset(&ended);
    sigaddset(&ended, SIGCHLD);
    sigprocmask(SIG_BLOCK, &ended, &before);
    pid_t child = 0;
    process_tree_adopt();
    int problem = start_with_waits(arguments, &before, &child, process->waits);
    if (problem == 0) {
        wait_until(child, &ended, process);
    }
    sigprocmask(SIG_SETMASK, &before, NULL);
    return problem == 0 || file_os_error(work.arena, problem, arguments[0], work.failure);
}
