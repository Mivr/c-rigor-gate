#define _POSIX_C_SOURCE 200809L

#include "child_process.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

enum { READ_END = 0, WRITE_END = 1, EXEC_FAILED = 255 };

struct child_pipes {
    int streams[CHILD_STREAM_COUNT][2];
    int report[2];
};

static bool make_pipe(int ends[2])
{
    if (pipe(ends) != 0) {
        ends[READ_END] = -1;
        ends[WRITE_END] = -1;
        return false;
    }
    return fcntl(ends[READ_END], F_SETFD, FD_CLOEXEC) == 0 && fcntl(ends[WRITE_END], F_SETFD, FD_CLOEXEC) == 0;
}

static void close_end(int *descriptor)
{
    if (*descriptor >= 0) {
        close(*descriptor);
        *descriptor = -1;
    }
}

static void close_pipes(struct child_pipes *pipes)
{
    for (size_t i = 0; i < CHILD_STREAM_COUNT; i++) {
        close_end(&pipes->streams[i][READ_END]);
        close_end(&pipes->streams[i][WRITE_END]);
    }
    close_end(&pipes->report[READ_END]);
    close_end(&pipes->report[WRITE_END]);
}

static bool open_pipes(struct child_pipes *pipes, bool has_input)
{
    static const struct child_pipes closed = {{{-1, -1}, {-1, -1}, {-1, -1}}, {-1, -1}};
    *pipes = closed;
    if (has_input) {
        if (!make_pipe(pipes->streams[STDIN_FILENO])) {
            return false;
        }
    } else {
        pipes->streams[STDIN_FILENO][READ_END] = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (pipes->streams[STDIN_FILENO][READ_END] < 0) {
            return false;
        }
    }
    return make_pipe(pipes->streams[STDOUT_FILENO]) && make_pipe(pipes->streams[STDERR_FILENO]) && make_pipe(pipes->report);
}

static bool above_standard(int *descriptor)
{
    if (*descriptor > STDERR_FILENO) {
        return true;
    }
    *descriptor = fcntl(*descriptor, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    return *descriptor >= 0;
}

static bool connect_streams(const struct child_pipes *pipes)
{
    int ends[CHILD_STREAM_COUNT] = {pipes->streams[STDIN_FILENO][READ_END], pipes->streams[STDOUT_FILENO][WRITE_END],
                                    pipes->streams[STDERR_FILENO][WRITE_END]};
    for (int i = 0; i < CHILD_STREAM_COUNT; i++) {
        if (!above_standard(&ends[i])) {
            return false;
        }
    }
    for (int i = 0; i < CHILD_STREAM_COUNT; i++) {
        if (dup2(ends[i], i) < 0) {
            return false;
        }
    }
    return true;
}

static int execute_first(const struct child_program *program)
{
    int kept = 0;
    for (size_t i = 0; program->candidates[i] != NULL; i++) {
        execve(program->candidates[i], program->arguments, program->environment);
        if (errno != ENOENT && errno != ENOTDIR && kept == 0) {
            kept = errno;
        }
    }
    return kept != 0 ? kept : errno;
}

static void become(const struct child_program *program, const struct child_pipes *pipes)
{
    int report = pipes->report[WRITE_END];
    signal(SIGPIPE, SIG_DFL);
    signal(SIGXFSZ, SIG_DFL);
    int problem = above_standard(&report) && connect_streams(pipes) ? execute_first(program) : errno;
    bool told = write(report, &problem, sizeof problem) == (ssize_t)sizeof problem;
    _exit(told ? EXEC_FAILED : EXEC_FAILED - 1);
}

static int await_execution(struct child_pipes *pipes, pid_t process)
{
    int problem = 0;
    close_end(&pipes->report[WRITE_END]);
    ssize_t count = read(pipes->report[READ_END], &problem, sizeof problem);
    while (count < 0 && errno == EINTR) {
        count = read(pipes->report[READ_END], &problem, sizeof problem);
    }
    if (count == 0) {
        return 0;
    }
    kill(process, SIGKILL);
    waitpid(process, NULL, 0);
    return count == (ssize_t)sizeof problem && problem != 0 ? problem : EIO;
}

static void hand_over(struct child_pipes *pipes, struct child_process *child)
{
    child->streams[STDIN_FILENO] = pipes->streams[STDIN_FILENO][WRITE_END];
    child->streams[STDOUT_FILENO] = pipes->streams[STDOUT_FILENO][READ_END];
    child->streams[STDERR_FILENO] = pipes->streams[STDERR_FILENO][READ_END];
    pipes->streams[STDIN_FILENO][WRITE_END] = -1;
    pipes->streams[STDOUT_FILENO][READ_END] = -1;
    pipes->streams[STDERR_FILENO][READ_END] = -1;
}

int child_process_start(const struct child_program *program, struct child_process *child)
{
    struct child_pipes pipes;
    int problem = open_pipes(&pipes, program->has_input) ? 0 : errno;
    if (problem == 0) {
        child->process = fork();
        problem = child->process < 0 ? errno : 0;
    }
    if (problem == 0 && child->process == 0) {
        become(program, &pipes);
    }
    if (problem == 0) {
        problem = await_execution(&pipes, child->process);
    }
    if (problem == 0) {
        hand_over(&pipes, child);
    }
    close_pipes(&pipes);
    return problem;
}
