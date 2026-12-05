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
    {.name = "x.same", .layout = "item", .external = 0},
    {.name = "x.same", .layout = "item", .external = 1},
    {.name = "Upper", .layout = "item", .external = 0},
    {.name = "x-dash", .layout = "item", .external = 0},
    {.name = "", .layout = "item", .external = 0},
};
