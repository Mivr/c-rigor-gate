#define _POSIX_C_SOURCE 200809L

#include "child.h"

#include "child_path.h"
#include "child_process.h"
#include "file_io.h"
#include "interrupts.h"
#include "native_text.h"
#include "pyrepr.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { READ_CHUNK = 1 << 16, MILLISECONDS = 1000, NANOSECONDS_PER_MILLISECOND = 1000000, FIRST_PAUSE = 100000, LONGEST_PAUSE = 50000000 };
enum { STATUS_LOST = SIGKILL, INTERRUPT_MILLISECONDS = 200 };

struct watch {
    const char *path;
    long long quiet_milliseconds;
    long long quiet_deadline;
    long long seen_size;
};

struct exchange {
    struct child_process child;
    struct text unsent;
    struct buffer received[CHILD_STREAM_COUNT];
    long long deadline;
    bool late;
    struct watch *watch;
};

static long long now(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long long)time.tv_sec * MILLISECONDS + time.tv_nsec / NANOSECONDS_PER_MILLISECOND;
}

void child_seal_descriptors(void)
{
    enum { LAST_SEALED = 1024 };
    for (int descriptor = STDERR_FILENO + 1; descriptor < LAST_SEALED; descriptor++) {
        fcntl(descriptor, F_SETFD, FD_CLOEXEC);
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGXFSZ, SIG_IGN);
    signal(SIGCHLD, SIG_DFL);
}

extern char **environ;

static char **copied_strings(struct arena *arena, const char *const *strings)
{
    size_t count = 0;
    while (strings[count] != NULL) {
        count++;
    }
    char **copies = arena_allocate(arena, (count + 1) * sizeof *copies);
    for (size_t i = 0; i < count; i++) {
        copies[i] = arena_copy(arena, strings[i], strlen(strings[i]));
    }
    copies[count] = NULL;
    return copies;
}

static char **native_arguments(struct arena *arena, const struct child_call *call)
{
    char **arguments = arena_allocate(arena, (call->count + 1) * sizeof *arguments);
    for (size_t i = 0; i < call->count; i++) {
        if (memchr(call->arguments[i].bytes, '\0', call->arguments[i].length) != NULL) {
            return NULL;
        }
        arguments[i] = arena_copy(arena, call->arguments[i].bytes, call->arguments[i].length);
    }
    arguments[call->count] = NULL;
    return arguments;
}

static void close_stream(struct exchange *exchange, int stream)
{
    if (exchange->child.streams[stream] >= 0) {
        close(exchange->child.streams[stream]);
        exchange->child.streams[stream] = -1;
    }
}

static int send_input(struct exchange *exchange)
{
    ssize_t count = write(exchange->child.streams[STDIN_FILENO], exchange->unsent.bytes, exchange->unsent.length);
    if (count < 0 && errno != EPIPE) {
        return errno == EINTR || errno == EAGAIN ? 0 : errno;
    }
    size_t sent = count < 0 ? exchange->unsent.length : (size_t)count;
    exchange->unsent.bytes += sent;
    exchange->unsent.length -= sent;
    if (exchange->unsent.length == 0) {
        close_stream(exchange, STDIN_FILENO);
    }
    return 0;
}

static int receive(struct exchange *exchange, int stream)
{
    struct buffer *out = &exchange->received[stream];
    ssize_t count = read(exchange->child.streams[stream], buffer_reserve(out, READ_CHUNK), READ_CHUNK);
    if (count > 0) {
        buffer_commit(out, (size_t)count);
    } else if (count == 0) {
        close_stream(exchange, stream);
    }
    return count < 0 && errno != EINTR ? errno : 0;
}

static int serve(struct exchange *exchange, const struct pollfd *polls)
{
    int problem = 0;
    for (int stream = 0; stream < CHILD_STREAM_COUNT && problem == 0; stream++) {
        if (polls[stream].revents != 0) {
            problem = stream == STDIN_FILENO ? send_input(exchange) : receive(exchange, stream);
        }
    }
    return problem;
}

static void notice_progress(struct exchange *exchange)
{
    struct watch *watch = exchange->watch;
    struct stat facts;
    if (watch == NULL || stat(watch->path, &facts) != 0 || (long long)facts.st_size == watch->seen_size) {
        return;
    }
    watch->seen_size = (long long)facts.st_size;
    watch->quiet_deadline = now() + watch->quiet_milliseconds;
}

static bool is_quiet_first(const struct exchange *exchange)
{
    return exchange->watch != NULL && exchange->watch->quiet_deadline < exchange->deadline;
}

static long long soonest(const struct exchange *exchange)
{
    return is_quiet_first(exchange) ? exchange->watch->quiet_deadline : exchange->deadline;
}

static bool is_open(const struct exchange *exchange)
{
    return exchange->child.streams[0] >= 0 || exchange->child.streams[1] >= 0 || exchange->child.streams[2] >= 0;
}

static int exchange_streams(struct exchange *exchange)
{
    int problem = 0;
    while (problem == 0 && !interrupts_came() && is_open(exchange)) {
        notice_progress(exchange);
        long long left = soonest(exchange) - now();
        exchange->late = left <= 0;
        if (exchange->late) {
            return 0;
        }
        struct pollfd polls[CHILD_STREAM_COUNT] = {{exchange->child.streams[0], POLLOUT, 0},
                                                   {exchange->child.streams[1], POLLIN, 0},
                                                   {exchange->child.streams[2], POLLIN, 0}};
        int ready = poll(polls, CHILD_STREAM_COUNT, left < INTERRUPT_MILLISECONDS ? (int)left : INTERRUPT_MILLISECONDS);
        if (ready > 0) {
            problem = serve(exchange, polls);
        } else if (ready < 0 && errno != EINTR) {
            problem = errno;
        }
    }
    return problem;
}

static int wait_for_end(struct exchange *exchange)
{
    int status = STATUS_LOST;
    long pause = FIRST_PAUSE;
    while (waitpid(exchange->child.process, &status, WNOHANG) == 0) {
        notice_progress(exchange);
        exchange->late = exchange->late || interrupts_came() || now() >= soonest(exchange);
        if (exchange->late) {
            kill(exchange->child.process, SIGKILL);
            waitpid(exchange->child.process, &status, 0);
            break;
        }
        struct timespec time = {0, pause};
        nanosleep(&time, NULL);
        pause = pause * 2 > LONGEST_PAUSE ? LONGEST_PAUSE : pause * 2;
    }
    return WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status);
}

static void add_command(struct buffer *message, const struct child_call *call)
{
    buffer_add_string(message, "Command '[");
    for (size_t i = 0; i < call->count; i++) {
        buffer_add_string(message, i > 0 ? ", " : "");
        if (i < call->native_from) {
            pyrepr_text(message, call->arguments[i]);
        } else {
            pyrepr_bytes(message, call->arguments[i]);
        }
    }
    buffer_add_string(message, "]'");
}

static bool refuse_late(struct arena *arena, const struct child_call *call, bool is_quiet, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    add_command(&message, call);
    buffer_add_string(&message, is_quiet ? " made no progress for " : " timed out after ");
    buffer_add_signed(&message, is_quiet ? call->quiet_seconds : call->timeout_seconds);
    buffer_add_string(&message, is_quiet ? " seconds: its event log did not grow" : " seconds");
    return failure_raise(failure, "TimeoutExpired", buffer_text(&message));
}

static struct watch *watch_of(struct arena *arena, const struct child_call *call)
{
    struct watch *watch = arena_allocate(arena, sizeof *watch);
    watch->path = call->watched;
    watch->quiet_milliseconds = (long long)call->quiet_seconds * MILLISECONDS;
    watch->quiet_deadline = now() + watch->quiet_milliseconds;
    watch->seen_size = -1;
    return watch;
}

static void prepare(struct exchange *exchange, struct arena *arena, const struct child_call *call)
{
    exchange->unsent = call->input == NULL ? text_of("") : *call->input;
    exchange->deadline = now() + (long long)call->timeout_seconds * MILLISECONDS;
    exchange->watch = call->watched == NULL ? NULL : watch_of(arena, call);
    for (size_t i = 0; i < CHILD_STREAM_COUNT; i++) {
        buffer_start(&exchange->received[i], arena);
    }
    if (exchange->child.streams[STDIN_FILENO] >= 0) {
        fcntl(exchange->child.streams[STDIN_FILENO], F_SETFL, O_NONBLOCK);
    }
    if (exchange->unsent.length == 0) {
        close_stream(exchange, STDIN_FILENO);
    }
}

static int converse(struct exchange *exchange, struct child_result *result)
{
    int problem = exchange_streams(exchange);
    exchange->late = exchange->late || problem != 0;
    for (int stream = 0; stream < CHILD_STREAM_COUNT; stream++) {
        close_stream(exchange, stream);
    }
    result->code = wait_for_end(exchange);
    result->output = buffer_text(&exchange->received[STDOUT_FILENO]);
    result->errors = buffer_text(&exchange->received[STDERR_FILENO]);
    return problem;
}

static bool child_run(struct arena *arena, const struct child_call *call, struct child_result *result, struct failure *failure)
{
    char **arguments = native_arguments(arena, call);
    if (arguments == NULL) {
        return failure_raise(failure, "ValueError", text_of("embedded null byte"));
    }
    struct text path = child_path(arena);
    char **others = call->environment == NULL ? environ : copied_strings(arena, call->environment);
    struct child_program program = {child_path_candidates(arena, path, call->arguments[0]), arguments, child_path_environment(arena, path, others),
                                    call->input != NULL};
    struct exchange *exchange = arena_allocate(arena, sizeof *exchange);
    memset(exchange, 0, sizeof *exchange);
    int problem = child_process_start(&program, &exchange->child);
    if (problem != 0) {
        return file_os_error(arena, problem, exchange->child.process > 0 ? arguments[0] : NULL, failure);
    }
    prepare(exchange, arena, call);
    problem = converse(exchange, result);
    if (problem != 0 || interrupts_came()) {
        return file_os_error(arena, problem != 0 ? problem : EINTR, NULL, failure);
    }
    return !exchange->late || refuse_late(arena, call, is_quiet_first(exchange), failure);
}

bool child_run_or_refuse(struct arena *arena, const struct child_call *call, struct child_result *result, struct failure *failure)
{
    struct failure problem;
    failure_clear(&problem);
    if (child_run(arena, call, result, &problem)) {
        return true;
    }
    if (failure_is_value_error(&problem)) {
        return failure_raise(failure, problem.kind, problem.message);
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "cannot run ");
    buffer_add_text(&message, call->arguments[0]);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, problem.message);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}
