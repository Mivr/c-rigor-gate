#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int growth_plain(int value);
int growth_forked(int value);
int growth_threaded(int value);
int growth_harness_step(int value);

const unsigned long growth_data_word = 7;

__attribute__((section("__sancov_pcs"), used)) static const uintptr_t harness_entries[] = {
    (uintptr_t)&growth_harness_step, 1, (uintptr_t)&growth_data_word, 0};

__attribute__((noinline)) int growth_harness_step(int value)
{
    return value > 0 ? value * 3 : value - 1;
}

static void *threaded(void *unused)
{
    growth_threaded(unused == NULL ? 5 : 6);
    return NULL;
}

static int forked(void)
{
    pid_t child = fork();
    if (child == 0) {
        growth_forked(5);
        _exit(0);
    }
    int status = 1;
    return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
}

static int spawned(void)
{
    pthread_t thread;
    if (pthread_create(&thread, NULL, threaded, NULL) != 0) {
        return 1;
    }
    for (int round = 0; round < 1000; round++) {
        growth_harness_step(round);
    }
    return pthread_join(thread, NULL) == 0 ? 0 : 1;
}

int main(int count, char **words)
{
    const char *mode = count > 1 ? words[1] : "plain";
    int code = growth_harness_step(count) > 0 && growth_data_word == 7 ? 0 : 3;
    if (strcmp(mode, "fork") == 0) {
        return code + forked();
    }
    if (strcmp(mode, "thread") == 0) {
        return code + spawned();
    }
    return code + (growth_plain(5) > 0 ? 0 : 1);
}
