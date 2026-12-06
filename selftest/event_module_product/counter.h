#ifndef SELFTEST_EVENTS_COUNTER_H
#define SELFTEST_EVENTS_COUNTER_H

#include <stdint.h>

typedef struct {
    uint64_t orders;
    int64_t total;
} counter_seen;

typedef struct {
    counter_seen seen;
} counter_state;

#endif
