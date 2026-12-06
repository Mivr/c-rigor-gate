#include "counts/counts_catalog.h"

const ev_entry counts_add_entry = {.name = "counts.add", .fixed_bytes = sizeof(counts_add)};
const ev_entry counts_added_entry = {.name = "counts.added", .fixed_bytes = sizeof(counts_added)};
const ev_entry counts_refused_entry = {.name = "counts.refused", .fixed_bytes = sizeof(counts_refused)};
const ev_entry roll_present_entry = {.name = "roll.present", .fixed_bytes = sizeof(roll_present)};
const ev_entry ev_rt_started_entry = {.name = "rt.started", .fixed_bytes = sizeof(ev_started)};
