#ifndef SELFTEST_EVENTS_SHOP_H
#define SELFTEST_EVENTS_SHOP_H

#include "selftest/scratch_events/ev.h"

typedef struct {
    uint64_t order;
    int64_t total;
} shop_placed;

typedef struct {
    uint64_t order;
} shop_taken;

extern const ev_entry shop_placed_entry;
extern const ev_entry shop_taken_entry;
extern const ev_catalog shop_catalog;

#endif
