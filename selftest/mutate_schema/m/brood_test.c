#include "ctest/ctest.h"
#include "brood.h"

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/* The module runs in a child that starts a session of its own: not in the test's process group (which ctest kills),
 * not in the runner's. A mutant that spins there is only found by the CPU time of the whole tree. */
static void t_session(ctest_t *t)
{
    int status = 0;
    pid_t pid = fork();
    CHECK(t, pid >= 0);
    if (pid == 0) {
        if (setsid() < 0) {
            _exit(3);
        }
        _exit(brood_spin(5) == 0 ? 0 : 1);
    }
    CHECK(t, waitpid(pid, &status, 0) == pid);
    CHECK(t, WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

/* Every run, the unmutated one too, leaves an orphan behind: a grandchild in a session of its own that sleeps for
 * 30 s after its parent has exited. Nobody waits for it; the engine must kill and reap it after the run. */
static void t_orphan(ctest_t *t)
{
    int status = 0;
    pid_t pid = fork();
    CHECK(t, pid >= 0);
    if (pid == 0) {
        if (fork() == 0) {
            (void)setsid();
            (void)sleep(30);
        }
        _exit(0);
    }
    CHECK(t, waitpid(pid, &status, 0) == pid);
    CHECK_EQ_I64(t, (long)brood_spin(3), 0);
}

CTEST_SUITE("brood", { "session", t_session }, { "orphan", t_orphan })
