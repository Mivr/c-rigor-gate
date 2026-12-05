#include "arena.h"
#include "buffer.h"
#include "file_io.h"

#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { LONGEST = 2000, COMMAND_WORD = 6, SIGNAL_CODES = 128, EXIT_BROKEN = 2 };

struct sweep {
    const char *name;
    const char *errors;
    const char *part;
    const char *work;
    const char *library;
    char **command;
};

struct outcome {
    int code;
    struct text result;
    struct text failed;
};

static void stop(const char *problem)
{
    fprintf(stderr, "sweep: %s\n", problem);
    exit(EXIT_BROKEN);
}

static char *joined(struct arena *arena, const char *before, const char *after)
{
    struct text text = buffer_wrapped(arena, before, text_of(after), "");
    return arena_copy(arena, text.bytes, text.length);
}

static char *number_text(struct arena *arena, size_t number)
{
    struct buffer digits;
    buffer_start(&digits, arena);
    buffer_add_unsigned(&digits, number);
    return arena_copy(arena, digits.bytes, digits.length);
}

static pid_t start(char **command, char **environment)
{
    posix_spawn_file_actions_t actions;
    pid_t child = 0;
    if (posix_spawn_file_actions_init(&actions) != 0 || posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDWR, 0) != 0 ||
        posix_spawn_file_actions_adddup2(&actions, STDIN_FILENO, STDOUT_FILENO) != 0 ||
        posix_spawn_file_actions_adddup2(&actions, STDIN_FILENO, STDERR_FILENO) != 0 ||
        posix_spawn(&child, command[0], &actions, NULL, command, environment) != 0) {
        stop("cannot start the program");
    }
    posix_spawn_file_actions_destroy(&actions);
    return child;
}

static int exit_code(pid_t child)
{
    int status = 0;
    if (waitpid(child, &status, 0) != child) {
        stop("cannot wait for the program");
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : SIGNAL_CODES + WTERMSIG(status);
}

static struct text content(struct arena *arena, const char *path)
{
    struct text text = {NULL, 0};
    struct text found = {NULL, 0};
    if (access(path, F_OK) != 0) {
        return text;
    }
    if (file_try_read(arena, path, &found) != 0 || unlink(path) != 0) {
        stop("cannot read and remove what the program wrote");
    }
    text.bytes = arena_copy(arena, found.bytes, found.length);
    text.length = found.length;
    return text;
}

static struct outcome run(const struct sweep *sweep, struct arena *arena, size_t number)
{
    char *report = joined(arena, sweep->work, "/report");
    char *environment[] = {"PATH=/usr/bin:/bin",
                           "LANG=C",
                           joined(arena, "TMPDIR=", sweep->work),
                           number == 0 ? NULL : joined(arena, "LD_PRELOAD=", sweep->library),
                           joined(arena, "FAIL_LOOK=", number_text(arena, number)),
                           joined(arena, "FAIL_PART=", sweep->part),
                           joined(arena, "FAIL_REPORT=", report),
                           NULL};
    struct outcome outcome = {exit_code(start(sweep->command, environment)), {NULL, 0}, {NULL, 0}};
    outcome.result = content(arena, joined(arena, sweep->work, "/out.json"));
    outcome.failed = content(arena, report);
    return outcome;
}

static bool is_error(const struct sweep *sweep, const struct outcome *outcome)
{
    return outcome->code > 0 && outcome->code < 10 && strchr(sweep->errors, '0' + outcome->code) != NULL;
}

static bool is_same(const struct outcome *left, const struct outcome *right)
{
    return left->code == right->code && (left->result.bytes == NULL) == (right->result.bytes == NULL) && text_equal(left->result, right->result);
}

static bool fault(const struct sweep *sweep, const struct outcome *wanted, size_t number, size_t *wrong)
{
    struct arena arena;
    arena_open(&arena);
    struct outcome outcome = run(sweep, &arena, number);
    bool failed = outcome.failed.bytes != NULL;
    if (failed && !is_error(sweep, &outcome) && !is_same(&outcome, wanted)) {
        *wrong += 1;
        fprintf(stderr, "# %s: exit %d instead of %d after a failed %.*s\n", sweep->name, outcome.code, wanted->code, (int)outcome.failed.length,
                outcome.failed.bytes);
    }
    arena_close(&arena);
    return failed;
}

static bool sweep_all(const struct sweep *sweep, const struct outcome *wanted)
{
    size_t wrong = 0;
    size_t count = 0;
    while (count <= LONGEST && fault(sweep, wanted, count + 1, &wrong)) {
        count++;
    }
    bool right = wrong == 0 && count > 0 && count <= LONGEST;
    printf("%s - %s: %zu faults, %zu with another result\n", right ? "ok" : "not ok", sweep->name, count, wrong);
    return right;
}

int main(int argument_count, char **arguments)
{
    if (argument_count <= COMMAND_WORD) {
        stop("NAME ERRORS PART WORK LIBRARY PROGRAM [WORD...]");
    }
    struct sweep sweep = {arguments[1], arguments[2], arguments[3], arguments[4], arguments[5], arguments + COMMAND_WORD};
    struct arena arena;
    arena_open(&arena);
    struct outcome wanted = run(&sweep, &arena, 0);
    bool right = true;
    if (is_error(&sweep, &wanted)) {
        printf("ok - %s: an error without a fault\n", sweep.name);
    } else {
        right = sweep_all(&sweep, &wanted);
    }
    arena_close(&arena);
    return right ? EXIT_SUCCESS : EXIT_FAILURE;
}
