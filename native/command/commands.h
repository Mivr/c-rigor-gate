#ifndef RIGOR_COMMANDS_H
#define RIGOR_COMMANDS_H

#include "command.h"

struct command_list {
    const struct command_entry *const *items;
    size_t count;
};

int commands_main(int argument_count, char **arguments, const struct command_list *graders);

#endif
