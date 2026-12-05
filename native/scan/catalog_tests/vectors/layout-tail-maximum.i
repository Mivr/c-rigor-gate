struct catalog_range {
    const char *field;
    long long low;
    long long high;
};

struct catalog_entry {
    const char *name;
    const char *layout;
    int external;
    uint32_t tail_max;
    struct catalog_range ranges[4];
};

typedef struct {
    uint32_t count;
    uint8_t text[];
} lt;

typedef struct {
    uint32_t count;
} lf;

static const struct catalog_entry catalog[] = {
    {.name = "m.none", .layout = "lt", .external = 0, .tail = "text", .tail_count = "count"},
    {.name = "m.zero", .layout = "lt", .external = 0, .tail_max = 0, .tail = "text", .tail_count = "count"},
    {.name = "m.fixed", .layout = "lf", .external = 0, .tail_max = 4},
};
