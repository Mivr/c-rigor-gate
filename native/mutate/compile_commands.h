#ifndef RIGOR_COMPILE_COMMANDS_H
#define RIGOR_COMPILE_COMMANDS_H

#include "options.h"
#include "work.h"

int compile_one_run(struct work work, struct arguments arguments, const struct list *command);
int compile_batch_run(struct work work, struct arguments arguments, const struct list *command);

#endif
