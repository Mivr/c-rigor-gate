typedef struct {
    uint32_t code;
    char words[4];
} rt_stopped;
static const ev_field rt_stopped_fields[] = {
    {"code", EV_U32, EV_PLAIN, __builtin_offsetof(rt_stopped, code), 1, 1, 0, 255},
    {"words", EV_CHAR, EV_PLAIN, __builtin_offsetof(rt_stopped, words), 4, 0, 0, 0},
};
const ev_entry rt_stopped_entry = {"rt.stopped", EV_INTERNAL, EV_RECORDED_ONLY, sizeof(rt_stopped), rt_stopped_fields, 2};
static const ev_entry *const rt_entries[] = {&rt_stopped_entry};
const ev_catalog rt_catalog = {"rt", 0, rt_entries, 1, ((void*)0), 0};
