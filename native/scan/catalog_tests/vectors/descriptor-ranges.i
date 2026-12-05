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
    uint32_t person;
    uint8_t kind;
    uint8_t flags;
    uint16_t reserved;
} item;

static const struct catalog_entry catalog[] = {
    {.name = "r.unknown", .layout = "item", .external = 0, .ranges = {{"colour", 0, 1}}},
    {.name = "r.reversed", .layout = "item", .external = 0, .ranges = {{"kind", 4, 1}}},
    {.name = "r.outside", .layout = "item", .external = 0, .ranges = {{"kind", 0, 256}, {"reserved", -1, 0}}},
    {.name = "r.twice", .layout = "item", .external = 0, .ranges = {{"kind", 0, 1}, {"kind", 0, 2}}},
    {.name = "r.edges", .layout = "item", .external = 0, .ranges = {{"kind", 0, 255}, {"person", 0, 0xffffffff}}},
};
