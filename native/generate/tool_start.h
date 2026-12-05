#ifndef RIGOR_TOOL_START_H
#define RIGOR_TOOL_START_H

#include "options.h"

typedef int tool_runner(struct arena *arena, struct arguments arguments);

int tool_start(int argument_count, char **arguments, tool_runner *run);

#endif
