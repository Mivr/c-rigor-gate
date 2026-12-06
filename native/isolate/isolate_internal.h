#ifndef RIGOR_ISOLATE_INTERNAL_H
#define RIGOR_ISOLATE_INTERNAL_H

#include "isolate.h"

#include <stdint.h>

enum { isolate_secret_words = 3, isolate_wait_ms = 30000 };

struct isolate_message {
    int code;
    int descriptor;
    bool ended;
};

_Noreturn void isolate_child_run(const struct isolate_plan *plan, char *const *environment, int channel, pid_t parent);
bool isolate_landlock_restrict(const struct isolate_plan *plan);
char **isolate_environment_make(const struct isolate_plan *plan);
bool isolate_filter_install(pid_t self, const uint64_t *secret);
bool isolate_channel_send(int channel, int code, int descriptor);
bool isolate_channel_receive(int channel, long time_limit_ms, struct isolate_message *message);
void isolate_tree_adopt(void);
void isolate_tree_end(pid_t session, struct rusage *usage);
long isolate_call(long number, long first, long second, long third);

#endif
