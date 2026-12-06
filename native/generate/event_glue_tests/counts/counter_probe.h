#ifndef EVENT_GLUE_TESTS_COUNTS_COUNTER_PROBE_H
#define EVENT_GLUE_TESTS_COUNTS_COUNTER_PROBE_H

#include <stdint.h>

typedef struct {
    uint64_t ticket;
    uint64_t starts;
    uint32_t tail_length;
    uint32_t handled;
    const unsigned char *tail_start;
} counter_probe;

extern counter_probe counter_seen;

#endif
