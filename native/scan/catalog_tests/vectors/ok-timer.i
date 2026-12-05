typedef struct {
    uint64_t when;
    uint32_t lap_count;
    uint32_t reserved;
} timer_beat;
typedef struct {
    uint32_t lap;
    int16_t shift;
    uint16_t reserved;
} timer_lap;
static const ev_field timer_beat_fields[] = {
    {.name = "when", .scalar = EV_U64, .offset = __builtin_offsetof(timer_beat, when), .count = 1},
    {.name = "lap_count", .scalar = EV_U32, .role = EV_TAIL_COUNT, .offset = __builtin_offsetof(timer_beat, lap_count), .count = 1},
    {.name = "reserved", .scalar = EV_U32, .role = EV_RESERVED, .offset = __builtin_offsetof(timer_beat, reserved), .count = 1},
};
static const ev_field timer_lap_fields[] = {
    {.name = "lap", .scalar = EV_U32, .offset = __builtin_offsetof(timer_lap, lap), .count = 1},
    {.name = "shift", .scalar = EV_I16, .offset = __builtin_offsetof(timer_lap, shift), .count = 1, .bounded = 1, .low = -720, .high = 840},
    {.name = "reserved", .scalar = EV_U16, .role = EV_RESERVED, .offset = __builtin_offsetof(timer_lap, reserved), .count = 1},
};
const ev_entry timer_beat_entry = {
    .name = "timer.beat", .border = EV_EXTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(timer_beat),
    .fields = timer_beat_fields, .field_count = sizeof timer_beat_fields / sizeof timer_beat_fields[0],
    .tail = EV_TAIL_RECORDS, .tail_max_bytes = 4 * sizeof(timer_lap), .tail_record_bytes = sizeof(timer_lap),
    .tail_fields = timer_lap_fields, .tail_field_count = sizeof timer_lap_fields / sizeof timer_lap_fields[0]};
static const ev_entry *const timer_entries[] = {&timer_beat_entry};
const ev_catalog timer_library = {
    .name = "timer", .scope = 16, .entries = timer_entries, .entry_count = sizeof timer_entries / sizeof timer_entries[0],
    .libraries = ((void*)0), .library_count = 0};
