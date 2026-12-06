#define _POSIX_C_SOURCE 200809L

#include "isolate_attempts.h"
#include "isolate_cases.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int __lsan_do_recoverable_leak_check(void) __attribute__((weak));

enum { path_bytes = 4096, name_bytes = 32, case_seconds = 20 };

static char self_path[path_bytes];
static char base_path[path_bytes];

static const char *const case_files[] = {"scratch/out", "scratch/err", "scratch/own", "scratch/forked", "scratch/grandchild", "scratch/moved",
                                         "scratch/grandchild.part", "outputs/new", "outputs/existing", "outputs/parent", "outputs/open",
                                         "outputs/report", "outputs/link", "outputs/fifo"};

static bool make_case_directory(unsigned index)
{
    char name[name_bytes];
    snprintf(name, sizeof name, "%u", index);
    return chdir(base_path) == 0 && mkdir(name, 0700) == 0 && chdir(name) == 0 && mkdir("scratch", 0700) == 0 && mkdir("outputs", 0700) == 0;
}

static void remove_case_directory(unsigned index)
{
    char name[name_bytes];
    snprintf(name, sizeof name, "%u", index);
    if (chdir(base_path) != 0 || chdir(name) != 0) {
        return;
    }
    for (size_t i = 0; i < sizeof case_files / sizeof case_files[0]; i++) {
        unlink(case_files[i]);
    }
    rmdir("outputs/dir");
    rmdir("outputs/keep");
    rmdir("scratch/tmp");
    rmdir("scratch");
    rmdir("outputs");
    if (chdir(base_path) == 0) {
        rmdir(name);
    }
}

static pid_t start_sleeper(void)
{
    pid_t sleeper = fork();
    if (sleeper == 0) {
        for (;;) {
            pause();
        }
    }
    return sleeper;
}

static bool sleeper_lives(pid_t sleeper)
{
    int status = 0;
    bool lives = waitpid(sleeper, &status, WNOHANG) == 0;
    kill(sleeper, SIGKILL);
    waitpid(sleeper, &status, 0);
    if (!lives) {
        printf("# the sibling was ended by signal %d\n", WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    }
    return lives;
}

static bool supervised(const struct isolate_case *one, const struct case_world *world)
{
    fflush(stdout);
    pid_t supervisor = fork();
    if (supervisor == 0) {
        alarm(case_seconds);
        exit(one->check(world) ? 0 : 1);
    }
    int status = 0;
    if (supervisor < 0 || waitpid(supervisor, &status, 0) != supervisor) {
        return false;
    }
    if (WIFSIGNALED(status)) {
        printf("# the supervisor was ended by signal %d\n", WTERMSIG(status));
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static bool run_case(unsigned index, struct case_world *world)
{
    const struct isolate_case *one = &isolate_cases[index];
    if (one->sanitized_only && !world->sanitized) {
        printf("ok %u - %s # SKIP not a sanitized build\n", index + 1, one->name);
        return true;
    }
    world->sleeper = one->sibling ? start_sleeper() : -1;
    bool passed = make_case_directory(index) && supervised(one, world);
    if (one->sibling) {
        passed = sleeper_lives(world->sleeper) && passed;
    }
    remove_case_directory(index);
    printf("%s %u - %s\n", passed ? "ok" : "not ok", index + 1, one->name);
    return passed;
}

static bool prepare(void)
{
    const char *temporary = getenv("TMPDIR");
    ssize_t length = readlink("/proc/self/exe", self_path, sizeof self_path - 1);
    if (length <= 0) {
        return false;
    }
    self_path[length] = '\0';
    snprintf(base_path, sizeof base_path, "%s/isolate_test.XXXXXX", temporary != NULL && *temporary != '\0' ? temporary : "/tmp");
    return mkdtemp(base_path) != NULL;
}

int main(int count, char **words)
{
    if (count >= 3 && strcmp(words[1], "attempt") == 0) {
        return isolate_attempt(count - 2, words + 2);
    }
    if (!prepare()) {
        fprintf(stderr, "isolate_test: no work directory: %s\n", strerror(errno));
        return 1;
    }
    struct case_world world = {self_path, -1, __lsan_do_recoverable_leak_check != NULL};
    unsigned failed = 0;
    printf("1..%u\n", isolate_case_count);
    for (unsigned i = 0; i < isolate_case_count; i++) {
        failed += !run_case(i, &world);
    }
    rmdir(base_path);
    return failed == 0 ? 0 : 1;
}
