#ifndef EVENT_GLUE_TESTS_COUNTS_COUNTER_PROBE_H
#define EVENT_GLUE_TESTS_COUNTS_COUNTER_PROBE_H

#include <stdint.h>

enum { COUNTER_PEER_PLAN = 8 };

typedef struct {
    uint64_t ticket;
    uint64_t starts;
    uint32_t tail_length;
    uint32_t handled;
    const unsigned char *tail_start;
    uint32_t peer_plan[COUNTER_PEER_PLAN];
    uint32_t peer_count;
    uint32_t peer_sent;
} counter_probe;

extern counter_probe counter_seen;

#endif
