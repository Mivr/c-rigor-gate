#ifndef RIGOR_TREE_LIMITS_H
#define RIGOR_TREE_LIMITS_H

#include <stdbool.h>

struct tree_limits {
    int quiet_seconds;
    int longest_seconds;
};

struct tree_limits tree_limits(bool is_merge);

#endif
