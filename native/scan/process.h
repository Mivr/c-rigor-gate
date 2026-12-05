#ifndef RIGOR_SCAN_PROCESS_H
#define RIGOR_SCAN_PROCESS_H

#include "work.h"

struct finished_process {
    int return_code;
    struct text output;
    struct text errors;
};

void process_prepare_spawn(void);
bool process_run(struct work work, const struct list *command, struct finished_process *finished);

#endif
