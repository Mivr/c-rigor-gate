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

static const struct catalog_entry first[] = {
    {.name = "x.one", .layout = "item", .external = 0},
};

static const struct catalog_entry second[] = {
    {.name = "x.two", .layout = "item", .external = 0},
};
