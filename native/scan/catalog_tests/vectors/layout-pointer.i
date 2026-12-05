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
    uint8_t *text;
} lp;

typedef struct {
    uint64_t value, *other;
} lq;

static const struct catalog_entry catalog[] = {
    {.name = "p.pointer", .layout = "lp", .external = 0},
    {.name = "p.second", .layout = "lq", .external = 0},
};
