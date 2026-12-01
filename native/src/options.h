#ifndef RIGOR_OPTIONS_H
#define RIGOR_OPTIONS_H

#include "json.h"

enum option_kind { OPTION_FLAG, OPTION_VALUE, OPTION_INTEGER, OPTION_GROUP, OPTION_WORDS };

struct option_spec {
    const char *name;
    enum option_kind kind;
    size_t count;
    bool required;
};

struct option_parser {
    const char *program;
    const char *usage;
    const struct option_spec *specs;
    size_t count;
};

struct option_use {
    size_t option;
    char **values;
};

struct options {
    struct arena *arena;
    struct option_use *uses;
    size_t count;
    struct json_value *integer;
};

struct arguments {
    char **items;
    size_t count;
};

struct option_choice {
    size_t option;
    const char *const *values;
    size_t count;
};

struct options_parent {
    const char *program;
    const char *usage;
    const struct option_choice *choice;
};

enum options_outcome { OPTIONS_PARSED, OPTIONS_HELP, OPTIONS_WRONG };

enum options_outcome options_parse(const struct option_parser *parser, struct arguments arguments, struct options *options);
enum options_outcome options_parse_below(const struct options_parent *parent, const struct option_parser *parser,
                                         struct arguments arguments, struct options *options);
char *const *options_last_values(const struct options *options, size_t option);
const char *options_last(const struct options *options, size_t option);
size_t options_uses(const struct options *options, size_t option);
bool options_has(const struct options *options, size_t option);

#endif
