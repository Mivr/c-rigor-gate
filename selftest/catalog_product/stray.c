#include "selftest/scratch_catalog/ev.h"

typedef struct {
    uint8_t flag;
} stray_seen;

static const ev_field stray_seen_fields[] = {
    {"flag", EV_U8, EV_PLAIN, offsetof(stray_seen, flag), 1, 0, 0, 0},
};

const ev_entry stray_entry = {"stray.seen", EV_INTERNAL, EV_CONSUMED, sizeof(stray_seen), stray_seen_fields, 1};
