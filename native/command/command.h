#ifndef RIGOR_COMMAND_H
#define RIGOR_COMMAND_H

#include "buffer.h"
#include "judge.h"
#include "options.h"

struct command {
    struct judge_context context;
    struct options options;
    struct buffer out;
    const char *result_path;
    const char *result_gate;
};

typedef bool command_handler(struct command *command, int *exit_code);

struct command_entry {
    const char *name;
    const char *action;
    const struct option_parser *parser;
    const struct option_choice *choice;
    command_handler *run;
};

struct arena *command_arena(const struct command *command);
struct failure *command_failure(const struct command *command);
const char *command_option(const struct command *command, size_t option);
const char *command_second_option(const struct command *command, size_t option);
struct text command_option_text(const struct command *command, size_t option);
bool command_refuse(struct command *command, const struct buffer *message);
void command_message(const struct command *command, struct buffer *message);
bool command_print(struct command *command, const struct buffer *line);
bool command_print_path(struct command *command, const char *path);
int command_execute(const struct command_entry *entry, const struct options_parent *parent, struct arguments arguments);

#endif
