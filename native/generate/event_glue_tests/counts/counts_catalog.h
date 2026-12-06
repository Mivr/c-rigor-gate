#ifndef EVENT_GLUE_TESTS_COUNTS_COUNTS_CATALOG_H
#define EVENT_GLUE_TESTS_COUNTS_COUNTS_CATALOG_H

#include "ev/ev_contract.h"

typedef struct {
    uint64_t ticket;
    uint32_t counter;
    int32_t amount;
    uint16_t label_bytes;
    uint8_t reserved[6];
} counts_add;

typedef struct {
    uint64_t ticket;
    int64_t total;
    uint32_t counter;
    uint32_t reserved;
} counts_added;

typedef struct {
    uint64_t ticket;
    uint32_t counter;
    uint16_t reason;
    uint16_t reserved;
} counts_refused;

typedef struct {
    uint64_t starts;
    uint16_t system;
    uint16_t base;
    uint16_t label_bytes;
    uint16_t reserved;
} roll_present;

extern const ev_entry counts_add_entry;
extern const ev_entry counts_added_entry;
extern const ev_entry counts_refused_entry;
extern const ev_entry roll_present_entry;

#endif
