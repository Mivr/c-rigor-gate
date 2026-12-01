#define _POSIX_C_SOURCE 200809L

#include "process.h"

#include "file_io.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

enum { STREAM_COUNT = 2, READ_END = 0, WRITE_END = 1 };

struct child {
    pid_t process;
    int pipes[STREAM_COUNT][2];
    struct buffer streams[STREAM_COUNT];
};

static void close_descriptor(int *descriptor)
{
    if (*descriptor >= 0) {
        close(*descriptor);
        *descriptor = -1;
    }
}

static void close_pipes(struct child *child)
{
    for (size_t i = 0; i < STREAM_COUNT; i++) {
        close_descriptor(&child->pipes[i][READ_END]);
        close_descriptor(&child->pipes[i][WRITE_END]);
    }
}

static bool open_pipes(struct child *child, struct arena *arena)
{
    for (size_t i = 0; i < STREAM_COUNT; i++) {
        buffer_start(&child->streams[i], arena);
        child->pipes[i][READ_END] = -1;
        child->pipes[i][WRITE_END] = -1;
    }
    for (size_t i = 0; i < STREAM_COUNT; i++) {
        if (pipe(child->pipes[i]) != 0) {
            return false;
        }
        fcntl(child->pipes[i][READ_END], F_SETFD, FD_CLOEXEC);
        fcntl(child->pipes[i][WRITE_END], F_SETFD, FD_CLOEXEC);
    }
    return true;
}

static char **arguments_of(struct arena *arena, const struct list *command)
{
    char **arguments = arena_allocate(arena, (command->count + 1) * sizeof *arguments);
    for (size_t i = 0; i < command->count; i++) {
        struct text argument = list_text(command, i);
        arguments[i] = arena_copy(arena, argument.bytes, argument.length);
    }
    arguments[command->count] = NULL;
    return arguments;
}

static void seal_descriptors(void)
{
    DIR *stream = opendir("/proc/self/fd");
    const struct dirent *entry = stream == NULL ? NULL : readdir(stream);
    while (entry != NULL) {
        int descriptor = (int)strtol(entry->d_name, NULL, 10);
        if (descriptor > STDERR_FILENO) {
            fcntl(descriptor, F_SETFD, FD_CLOEXEC);
        }
        entry = readdir(stream);
    }
    if (stream != NULL) {
        closedir(stream);
    }
}

void process_prepare_spawn(void)
{
    seal_descriptors();
    signal(SIGPIPE, SIG_DFL);
    signal(SIGXFSZ, SIG_DFL);
}

static int spawn(struct child *child, char **arguments)
{
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, child->pipes[0][WRITE_END], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, child->pipes[1][WRITE_END], STDERR_FILENO);
    int problem = posix_spawnp(&child->process, arguments[0], &actions, NULL, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    return problem;
}

static size_t waiting_bytes(int descriptor)
{
    int count = 0;
    return ioctl(descriptor, FIONREAD, &count) == 0 && count > 0 ? (size_t)count : 1;
}

static int read_stream(struct child *child, size_t stream)
{
    struct buffer *out = &child->streams[stream];
    size_t waiting = waiting_bytes(child->pipes[stream][READ_END]);
    ssize_t count = read(child->pipes[stream][READ_END], buffer_reserve(out, waiting), waiting);
    if (count > 0) {
        buffer_commit(out, (size_t)count);
    } else if (count == 0) {
        close_descriptor(&child->pipes[stream][READ_END]);
    } else if (errno != EINTR) {
        return errno;
    }
    return 0;
}

static int read_streams(struct child *child)
{
    while (child->pipes[0][READ_END] >= 0 || child->pipes[1][READ_END] >= 0) {
        struct pollfd polls[STREAM_COUNT] = {{child->pipes[0][READ_END], POLLIN, 0}, {child->pipes[1][READ_END], POLLIN, 0}};
        if (poll(polls, STREAM_COUNT, -1) < 0 && errno != EINTR) {
            return errno;
        }
        for (size_t i = 0; i < STREAM_COUNT; i++) {
            int problem = polls[i].revents != 0 ? read_stream(child, i) : 0;
            if (problem != 0) {
                return problem;
            }
        }
    }
    return 0;
}

static int wait_for(struct child *child, int *return_code)
{
    int status = 0;
    while (waitpid(child->process, &status, 0) < 0) {
        if (errno != EINTR) {
            return errno;
        }
    }
    *return_code = WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status);
    return 0;
}

static int collect(struct child *child, struct finished_process *finished)
{
    close_descriptor(&child->pipes[0][WRITE_END]);
    close_descriptor(&child->pipes[1][WRITE_END]);
    int problem = read_streams(child);
    close_pipes(child);
    int waited = wait_for(child, &finished->return_code);
    finished->output = buffer_text(&child->streams[0]);
    finished->errors = buffer_text(&child->streams[1]);
    return problem != 0 ? problem : waited;
}

bool process_run(struct work work, const struct list *command, struct finished_process *finished)
{
    struct child child;
    char **arguments = arguments_of(work.arena, command);
    process_prepare_spawn();
    int problem = open_pipes(&child, work.arena) ? spawn(&child, arguments) : errno;
    const char *named = problem == 0 ? NULL : arguments[0];
    if (problem == 0) {
        problem = collect(&child, finished);
    }
    close_pipes(&child);
    return problem == 0 || file_os_error(work.arena, problem, named, work.failure);
}
