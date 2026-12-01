#ifndef RIGOR_SCAN_ARGUMENTS_H
#define RIGOR_SCAN_ARGUMENTS_H

#include "work.h"

struct option {
    const char *name;
    size_t value_count;
    bool required;
    struct list values;
};

struct argument_parser {
    const char *program;
    struct option *options;
    size_t option_count;
    const char *positional_name;
    struct list positionals;
    const char *outer_program;
};

bool arguments_parse(struct work work, struct argument_parser *parser, int argument_count, char **arguments);
const char *option_string(const struct option *option);
int arguments_first_word(int argument_count, char **arguments);
int find_separator(int argument_count, char **arguments);

#endif
