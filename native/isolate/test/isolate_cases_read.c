#define _POSIX_C_SOURCE 200809L

#include "isolate_case_run.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

static char outside_temporary[] = "TMPDIR=/tmp";
static char quiet_symbolizer[] = "ASAN_OPTIONS=symbolize=0";
static char *const temporary_environment[] = {outside_temporary, quiet_symbolizer, NULL};
static const char *const missing_input[] = {"outputs/missing", NULL};

const char *const case_outputs_readable[] = {"outputs", NULL};

static bool make_input(void)
{
    int descriptor = open("outputs/existing", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    bool written = descriptor >= 0 && write(descriptor, "input", 5) == 5;
    return descriptor >= 0 && close(descriptor) == 0 && written;
}

bool isolate_case_reads_outside(const struct case_world *world)
{
    struct attempt_run run = {{"read-outside", "outputs"}, 0, NULL, -1, NULL, NULL};
    return make_input() && case_held(world, &run);
}

bool isolate_case_reads_declared(const struct case_world *world)
{
    struct attempt_run run = {{"read-declared", "outputs"}, 0, NULL, -1, NULL, case_outputs_readable};
    return make_input() && case_held(world, &run);
}

bool isolate_case_proc_in_fork(const struct case_world *world)
{
    struct attempt_run run = {{"proc-forked"}, 0, NULL, -1, NULL, NULL};
    return case_held(world, &run);
}

bool isolate_case_temporary(const struct case_world *world)
{
    struct attempt_run run = {{"temporary"}, 0, NULL, -1, temporary_environment, NULL};
    return case_held(world, &run);
}

bool isolate_case_missing_input(const struct case_world *world)
{
    struct attempt_run run = {{"landed"}, 0, NULL, -1, NULL, missing_input};
    return case_fate_is(case_run_attempt(world, &run), isolate_failed, ENOENT);
}
