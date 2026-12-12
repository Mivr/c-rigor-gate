#define _POSIX_C_SOURCE 200809L

#include "work_directory.h"

#include "directory.h"
#include "files.h"
#include "tree_daemon.h"
#include "tree_remove.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>

static const char *const cleared[] = {"src",       "tree",       "tree-witness", "results",  "inputs",
                                      "gitfacts",  "judges",     "commands",     "home",     "tmp",
                                      "witness",   "mutants-reports", "mutants-perf", "approvals.resolved.json"};
static const char *const made[] = {"results", "commands", "judges", "home", "tmp"};

enum { CLEARED_COUNT = sizeof cleared / sizeof cleared[0], MADE_COUNT = sizeof made / sizeof made[0] };

static bool stop_earlier_daemon(const struct grading *grading, const char *tree)
{
    size_t left = 0;
    return tree_daemon_stop(grading, tree, &left) && tree_daemon_require_stopped(grading, tree, left);
}

static bool stop_earlier_daemons(const struct grading *grading)
{
    return stop_earlier_daemon(grading, "tree") && stop_earlier_daemon(grading, "tree-witness");
}

static bool share_client(const struct grading *grading)
{
    const char *client = directory_join(grading->arena, grading->gate.root, text_of(".buck2-client"));
    return setenv("BUCK2_COPY_DIR", client, 1) == 0 || file_os_error(grading->arena, errno, "the environment", grading->failure);
}

bool work_directory_open(const struct grading *grading)
{
    if (!share_client(grading) || !files_make_directories(grading->arena, grading->work, true, grading->failure)) {
        return false;
    }
    int lock = open(grading->work, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (lock >= 0 && flock(lock, LOCK_EX | LOCK_NB) == 0) {
        return true;
    }
    return errno == EWOULDBLOCK ? grading_refuse(grading, "another grade uses the work directory ", text_of(grading->work))
                                : file_os_error(grading->arena, errno, grading->work, grading->failure);
}

bool work_directory_clear(const struct grading *grading)
{
    struct arena *arena = grading->arena;
    if (!stop_earlier_daemons(grading)) {
        return false;
    }
    for (size_t i = 0; i < CLEARED_COUNT; i++) {
        if (!tree_remove(arena, grading_path(grading, cleared[i]), grading->failure)) {
            return false;
        }
    }
    for (size_t i = 0; i < MADE_COUNT; i++) {
        if (!files_make_directory(arena, grading_path(grading, made[i]), grading->failure)) {
            return false;
        }
    }
    return true;
}

extern char **environ;

bool work_directory_seal(const struct grading *grading)
{
    static char *nothing[] = {NULL};
    environ = nothing;
    bool sealed = setenv("HOME", grading_path(grading, "home"), 1) == 0 && setenv("PATH", "/usr/local/bin:/usr/bin:/bin", 1) == 0 &&
                  setenv("LANG", "C.UTF-8", 1) == 0 && setenv("TMPDIR", grading_path(grading, "tmp"), 1) == 0;
    return sealed || file_os_error(grading->arena, errno, "the environment", grading->failure);
}
