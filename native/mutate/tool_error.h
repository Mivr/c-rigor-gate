#ifndef RIGOR_TOOL_ERROR_H
#define RIGOR_TOOL_ERROR_H

#include "options.h"
#include "work.h"

bool tool_exit(struct work work, const struct buffer *message);
bool tool_exit_literal(struct work work, const char *message);
bool tool_exit_status(struct work work, const char *before, int status);
bool tool_exit_farm(struct work work, const char *message);
bool tool_exit_farm_message(struct work work, const struct buffer *message);
int tool_error_report(struct arena *arena, const struct failure *failure);
bool tool_split_command(struct arena *arena, struct arguments *arguments, struct list *command);

#endif
