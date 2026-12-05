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

enum { yes = 1 };

static const struct catalog_entry catalog[] = {
    {.name = "x." "joined", .layout = "item", .external = 0},
    {.name = "x.escaped\\n", .layout = "item", .external = 0},
    {.name = "x.enumerator", .layout = "item", .external = yes},
    {.name = "x.two", .layout = "item", .external = 2},
    {.name = "x.negative", .layout = "item", .external = 0, .tail_max = -1},
    {.name = "x.ranges", .layout = "item", .external = 0, .ranges = {{"kind", 1}}},
    {.name = "x.octal", .layout = "item", .external = 010},
};
