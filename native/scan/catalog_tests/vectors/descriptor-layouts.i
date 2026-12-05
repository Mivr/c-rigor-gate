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

struct twice {
    uint32_t value;
};

typedef struct {
    uint64_t value;
} twice;

static const struct catalog_entry catalog[] = {
    {.name = "x.absent", .layout = "nothing", .external = 0},
    {.name = "x.ambiguous", .layout = "twice", .external = 0},
    {.name = "x.pointer", .layout = "item_pointer", .external = 0},
};

typedef item *item_pointer;
