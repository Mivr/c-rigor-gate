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
    uint8_t kind;
    uint32_t value;
} lf;

typedef struct {
    uint32_t value;
    uint8_t kind;
} le;

typedef struct {
    uint8_t kind;
    uint8_t more;
    uint8_t other;
    uint8_t last;
    uint64_t items[];
} lt;

static const struct catalog_entry catalog[] = {
    {.name = "i.field", .layout = "lf", .external = 0},
    {.name = "i.end", .layout = "le", .external = 0},
    {.name = "i.tail", .layout = "lt", .external = 0, .tail_max = 2, .tail = "records", .tail_count = "kind"},
};
