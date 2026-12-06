#ifndef EVENT_GLUE_TESTS_COUNTS_COUNTER_H
#define EVENT_GLUE_TESTS_COUNTS_COUNTER_H

#include <stdint.h>

#include "counts/counts_catalog.h"

enum { COUNTER_TOTALS = 64, COUNTER_SCRATCH_BYTES = 128 };

typedef struct {
    int64_t total[COUNTER_TOTALS];
    uint64_t changes;
} counter_totals;

typedef struct {
    uint32_t seen;
    uint32_t reserved;
} counter_book;

typedef struct {
    counter_totals totals;
    counter_book book;
    counter_book spare;
} counter_state;

typedef struct {
    unsigned char bytes[COUNTER_SCRATCH_BYTES];
} counter_scratch;

#endif
