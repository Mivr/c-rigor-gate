#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

long syscall(long number, ...);

enum await_end { await_exited, await_timed_out, await_broken, await_again };

enum { milliseconds = 1000, nanoseconds_per_millisecond = 1000000 };

static long now_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * milliseconds + time.tv_nsec / nanoseconds_per_millisecond;
}

static void close_held(int *descriptor)
{
    if (*descriptor >= 0) {
        close(*descriptor);
    }
    *descriptor = -1;
}

static void close_child(struct isolate_child *child)
{
    close_held(&child->channel);
    close_held(&child->pidfd);
    close_held(&child->listener);
}

static struct isolate_fate reap(struct isolate_child *child, enum isolate_kind kind)
{
    struct isolate_fate fate;
    int status = 0;
    memset(&fate, 0, sizeof fate);
    fate.kind = isolate_failed;
    kill(-child->pid, SIGKILL);
    long reaped = -1;
    do {
        reaped = syscall(__NR_wait4, (long)child->pid, &status, 0L, &fate.usage);
    } while (reaped < 0 && errno == EINTR);
    if (reaped == child->pid && kind != isolate_exited) {
        fate.kind = kind;
    } else if (reaped == child->pid) {
        fate.kind = WIFEXITED(status) ? isolate_exited : isolate_signalled;
        fate.code = WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status);
    }
    isolate_tree_end(child->pid, &fate.usage);
    close_child(child);
    return fate;
}

static bool abandon(struct isolate_child *child)
{
    child->error = errno != 0 ? errno : EPROTO;
    if (child->pid > 0) {
        kill(-child->pid, SIGKILL);
        kill(child->pid, SIGKILL);
        reap(child, isolate_failed);
    }
    close_child(child);
    return false;
}

static bool expect(struct isolate_child *child, bool end, int *descriptor)
{
    struct isolate_message message;
    if (!isolate_channel_receive(child->channel, isolate_wait_ms, &message)) {
        return false;
    }
    if (descriptor != NULL) {
        *descriptor = message.descriptor;
    } else if (message.descriptor >= 0) {
        close(message.descriptor);
    }
    errno = message.ended ? EPIPE : message.code;
    return message.ended == end && (end || message.code == 0);
}

static bool spawn(const struct isolate_plan *plan, char *const *environment, struct isolate_child *child)
{
    int pair[2];
    pid_t parent = getpid();
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0 || fcntl(pair[0], F_SETFD, FD_CLOEXEC) != 0 || fcntl(pair[1], F_SETFD, FD_CLOEXEC) != 0) {
        return false;
    }
    child->pid = fork();
    if (child->pid == 0) {
        close(pair[0]);
        isolate_child_run(plan, environment, pair[1], parent);
    }
    close(pair[1]);
    child->channel = pair[0];
    return child->pid > 0;
}

bool isolate_start(const struct isolate_plan *plan, struct isolate_child *child)
{
    *child = (struct isolate_child){-1, -1, -1, -1, 0};
    isolate_tree_adopt();
    char **environment = isolate_environment_make(plan);
    bool spawned = environment != NULL && spawn(plan, environment, child);
    int saved = errno;
    free(environment);
    errno = saved;
    if (!spawned) {
        return abandon(child);
    }
    child->pidfd = (int)isolate_call(__NR_pidfd_open, (long)child->pid, 0L, 0L);
    return child->pidfd >= 0 && expect(child, false, NULL) ? true : abandon(child);
}

bool isolate_go(struct isolate_child *child)
{
    char byte = 'g';
    if (write(child->channel, &byte, 1) != 1 || !expect(child, false, &child->listener)) {
        return abandon(child);
    }
    errno = 0;
    return expect(child, true, NULL) ? true : abandon(child);
}

static bool watch_ready(const struct isolate_watch *watch, struct pollfd *ready, pid_t child)
{
    short seen = ready->revents;
    ready->revents = 0;
    if ((seen & POLLIN) != 0) {
        return watch->ready(watch->context, child);
    }
    return (seen & (POLLERR | POLLHUP | POLLNVAL)) == 0;
}

static enum await_end await_once(struct pollfd *ready, long ends_ms)
{
    long left = ends_ms - now_ms();
    if (left <= 0) {
        return await_timed_out;
    }
    int found = poll(ready, 2, (int)(left < isolate_wait_ms ? left : isolate_wait_ms));
    if (found < 0) {
        return errno == EINTR ? await_again : await_broken;
    }
    return found > 0 && ready[0].revents != 0 ? await_exited : await_again;
}

static enum await_end await_exit(const struct isolate_child *child, long ends_ms, const struct isolate_watch *watch)
{
    struct pollfd ready[2] = {{child->pidfd, POLLIN, 0}, {watch != NULL ? watch->descriptor : -1, POLLIN, 0}};
    enum await_end end = await_again;
    while (end == await_again) {
        end = await_once(ready, ends_ms);
        if (end == await_again && !watch_ready(watch, &ready[1], child->pid)) {
            ready[1] = (struct pollfd){-1, 0, 0};
        }
    }
    return end;
}

struct isolate_fate isolate_finish(struct isolate_child *child, long time_limit_ms, const struct isolate_watch *watch)
{
    enum await_end end = await_exit(child, now_ms() + time_limit_ms, watch);
    if (end != await_exited) {
        kill(-child->pid, SIGKILL);
        kill(child->pid, SIGKILL);
    }
    if (end == await_broken) {
        child->error = errno;
    }
    return reap(child, end == await_exited ? isolate_exited : end == await_timed_out ? isolate_timed_out : isolate_failed);
}

void isolate_report_unavailable(FILE *stream, int error)
{
    fprintf(stream, "{\"probe\":\"unavailable\",\"errno\":%d,\"why\":\"isolate\"}\n", error);
    fflush(stream);
}
