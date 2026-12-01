#ifndef RIGOR_GROUP_ARGUMENTS_H
#define RIGOR_GROUP_ARGUMENTS_H

#include "options.h"
#include "work.h"

struct object_list {
    char **objects;
    size_t count;
};

struct group_test {
    const char *name;
    struct object_list objects;
};

struct group_item {
    const char *out;
    const char *prior;
    struct object_list objects;
};

struct group_arguments {
    bool stops;
    struct list tests;
    struct list items;
    struct object_list baseline;
};

bool group_arguments_parse(struct work work, struct arguments arguments, struct group_arguments *group);

#endif
