extern const ev_entry timer_beat_entry;
extern const ev_catalog timer_library;
typedef struct {
    uint32_t desk;
    uint32_t reserved;
} desk_opened;
static const ev_field desk_opened_fields[] = {
    {.name = "desk", .scalar = EV_U32, .offset = __builtin_offsetof(desk_opened, desk), .count = 1},
    {.name = "reserved", .scalar = EV_U32, .role = EV_RESERVED, .offset = __builtin_offsetof(desk_opened, reserved), .count = 1},
};
const ev_entry desk_opened_entry = {
    .name = "desk.opened", .border = EV_INTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(desk_opened),
    .fields = desk_opened_fields, .field_count = sizeof desk_opened_fields / sizeof desk_opened_fields[0]};
static const ev_entry *const desk_entries[] = {&desk_opened_entry, &timer_beat_entry};
static const ev_catalog *const desk_libraries[] = {&timer_library};
const ev_catalog desk_catalog = {
    .name = "shop.desk", .scope = 3, .entries = desk_entries, .entry_count = sizeof desk_entries / sizeof desk_entries[0],
    .libraries = desk_libraries, .library_count = sizeof desk_libraries / sizeof desk_libraries[0]};
