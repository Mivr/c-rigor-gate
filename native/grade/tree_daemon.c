#define _POSIX_C_SOURCE 200809L

#include "tree_daemon.h"

#include "directory.h"
#include "file_io.h"
#include "look.h"
#include "realpath.h"
#include "tree_limits.h"

#include <ctype.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { STOP_SECONDS = 30, KILL_SECONDS = 120, LINK_CAPACITY = 4096 };
enum { FIRST_PAUSE_NANOSECONDS = 20000000, LONGEST_PAUSE_NANOSECONDS = 1000000000 };

const char *tree_path(const struct grading *grading, const char *tree, const char *name)
{
    return directory_join(grading->arena, grading_path(grading, tree), text_of(name));
}

const char *tree_buck(const struct grading *grading, const char *tree)
{
    return tree_path(grading, tree, "gate/tools/buck2");
}

static const char *event_log_of(const struct grading *grading, const struct buck_call *buck)
{
    const char *log = NULL;
    for (size_t i = 1; i < buck->count; i++) {
        log = text_is(buck->words[i - 1], "--event-log") ? arena_copy(grading->arena, buck->words[i].bytes, buck->words[i].length) : log;
    }
    return log;
}

bool tree_buck_run(const struct grading *grading, const struct buck_call *buck, struct child_result *result)
{
    const char *product = directory_join(grading->arena, grading_path(grading, buck->tree), grading->options.cell);
    const struct text before[] = {text_of("env"), text_of("--chdir"), text_of(product), text_of("bash"), text_of(tree_buck(grading, buck->tree))};
    enum { BEFORE = sizeof before / sizeof before[0] };
    struct text *words = arena_allocate(grading->arena, (BEFORE + buck->count) * sizeof *words);
    memcpy(words, before, sizeof before);
    memcpy(words + BEFORE, buck->words, buck->count * sizeof *words);
    struct tree_limits limits = tree_limits(text_is(grading->options.tier, "merge"));
    struct child_call call = {words, BEFORE + buck->count, 0, NULL, NULL, limits.longest_seconds, event_log_of(grading, buck), limits.quiet_seconds};
    return child_run_or_refuse(grading->arena, &call, result, grading->failure);
}

static bool is_process(struct text name)
{
    bool digits = name.length > 0;
    for (size_t i = 0; i < name.length; i++) {
        digits = digits && isdigit((unsigned char)name.bytes[i]) != 0;
    }
    return digits;
}

static bool is_inside(struct arena *arena, struct text process, struct text root)
{
    struct buffer link;
    buffer_start(&link, arena);
    buffer_add_string(&link, "/proc/");
    buffer_add_text(&link, process);
    buffer_add_string(&link, "/cwd");
    char *where = arena_allocate(arena, LINK_CAPACITY);
    ssize_t length = readlink(buffer_text(&link).bytes, where, LINK_CAPACITY);
    if (length < 0 && errno != EACCES && errno != ESRCH) {
        look_note(buffer_text(&link).bytes, errno);
    }
    struct text directory = {where, length < 0 ? 0 : (size_t)length};
    return text_starts_with(directory, root) && (directory.length == root.length || directory.bytes[root.length] == '/');
}

static bool count_processes(const struct grading *grading, struct text root, size_t *count)
{
    struct arena scratch;
    struct directory_listing processes;
    struct failure problem;
    arena_open(&scratch);
    failure_clear(&problem);
    *count = 0;
    bool listed = directory_list(&scratch, "/proc", &processes, &problem) || grading_refuse(grading, "cannot list the processes: ", problem.message);
    for (size_t i = 0; listed && i < processes.count; i++) {
        *count += is_process(processes.names[i]) && is_inside(&scratch, processes.names[i], root) ? 1 : 0;
    }
    arena_close(&scratch);
    return listed;
}

static bool wait_for_exit(const struct grading *grading, struct text root, size_t *left)
{
    long pause = FIRST_PAUSE_NANOSECONDS;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    time_t last = now.tv_sec + STOP_SECONDS;
    bool listed = count_processes(grading, root, left);
    while (listed && *left > 0 && now.tv_sec <= last) {
        struct timespec wait = {pause / LONGEST_PAUSE_NANOSECONDS, pause % LONGEST_PAUSE_NANOSECONDS};
        nanosleep(&wait, NULL);
        pause = pause * 2 < LONGEST_PAUSE_NANOSECONDS ? pause * 2 : LONGEST_PAUSE_NANOSECONDS;
        listed = count_processes(grading, root, left);
        clock_gettime(CLOCK_MONOTONIC, &now);
    }
    return listed;
}

static bool ask_to_stop(const struct grading *grading, const char *tree)
{
    struct text words[] = {text_of("env"), text_of("--chdir"), text_of(grading_path(grading, tree)), text_of("bash"),
                           text_of(tree_buck(grading, tree)), text_of("kill")};
    struct child_call call = {words, sizeof words / sizeof words[0], 0, NULL, NULL, KILL_SECONDS, NULL, 0};
    struct child_result result;
    struct failure ignored;
    failure_clear(&ignored);
    return child_run_or_refuse(grading->arena, &call, &result, &ignored) && result.code == 0;
}

bool tree_daemon_stop(const struct grading *grading, const char *tree, size_t *left)
{
    struct text root;
    *left = 0;
    if (!file_is_regular(tree_buck(grading, tree))) {
        return true;
    }
    ask_to_stop(grading, tree);
    return python_realpath(grading->arena, text_of(grading_path(grading, tree)), &root, grading->failure) &&
           wait_for_exit(grading, root, left);
}

bool tree_daemon_require_stopped(const struct grading *grading, const char *tree, size_t left)
{
    struct buffer message;
    buffer_start(&message, grading->arena);
    buffer_add_unsigned(&message, left);
    buffer_add_string(&message, " process(es) still running in ");
    buffer_add_string(&message, grading_path(grading, tree));
    buffer_add_string(&message, " after `buck2 kill`");
    return left == 0 || failure_raise(grading->failure, "InternalError", buffer_text(&message));
}
