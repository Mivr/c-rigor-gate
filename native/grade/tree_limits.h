#ifndef RIGOR_TREE_LIMITS_H
#define RIGOR_TREE_LIMITS_H

struct tree_limits {
    int quiet_seconds;
    int longest_seconds;
};

struct tree_limits tree_limits(void);

#endif
