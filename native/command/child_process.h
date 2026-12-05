#ifndef RIGOR_CHILD_PROCESS_H
#define RIGOR_CHILD_PROCESS_H

#include "arena.h"

#include <stdbool.h>
#include <sys/types.h>

enum { CHILD_STREAM_COUNT = 3 };

struct child_program {
    char *const *candidates;
    char *const *arguments;
    char *const *environment;
    bool has_input;
};

struct child_process {
    pid_t process;
    int streams[CHILD_STREAM_COUNT];
};

int child_process_start(const struct child_program *program, struct child_process *child);

#endif
