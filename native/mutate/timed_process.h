#ifndef RIGOR_TIMED_PROCESS_H
#define RIGOR_TIMED_PROCESS_H

#include "work.h"

struct timed_process {
    double limit;
    int status;
    bool timed_out;
    bool starved;
    double wall;
};

bool timed_process_run(struct work work, const char *const *arguments, struct timed_process *process);

#endif
