#include "selftest/scratch_catalog/ev.h"

extern const ev_entry stray_entry;

static const ev_entry *const lonely_entries[] = {&stray_entry};

const ev_catalog lonely_catalog = {"shop.lonely", 2, lonely_entries, 1, NULL, 0};
