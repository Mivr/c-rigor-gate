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
    uint32_t after;
} lt;

static const struct catalog_entry catalog[] = {
    {.name = "t.middle", .layout = "lt", .external = 0, .tail_max = 8, .tail = "text", .tail_count = "count"},
};
