#ifndef RIGOR_ISOLATE_CASES_H
#define RIGOR_ISOLATE_CASES_H

#include <stdbool.h>
#include <sys/types.h>

struct case_world {
    const char *self;
    pid_t sleeper;
    bool sanitized;
};

struct isolate_case {
    const char *name;
    bool (*check)(const struct case_world *world);
    bool sibling;
    bool sanitized_only;
};

extern const struct isolate_case isolate_cases[];
extern const unsigned isolate_case_count;

#endif
