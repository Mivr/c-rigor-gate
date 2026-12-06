#include "selftest/scratch_catalog/base.h"

typedef struct {
    uint32_t code;
    char words[4];
} base_started;

static const ev_field base_started_fields[] = {
    {"code", EV_U32, EV_PLAIN, offsetof(base_started, code), 1, 1, 0, 255},
    {"words", EV_CHAR, EV_PLAIN, offsetof(base_started, words), 4, 0, 0, 0},
};

const ev_entry base_started_entry = {"base.started", EV_EXTERNAL, EV_RECORDED_ONLY, sizeof(base_started), base_started_fields, 2};

static const ev_entry *const base_entries[] = {&base_started_entry};

const ev_catalog base_catalog = {"base", 16, base_entries, 1, NULL, 0};
