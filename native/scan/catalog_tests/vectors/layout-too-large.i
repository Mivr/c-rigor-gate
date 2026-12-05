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
    uint8_t block[65505];
} lf;

typedef struct {
    uint32_t count;
    uint32_t reserved;
    uint32_t items[];
} lt;

typedef struct {
    uint32_t count;
    uint32_t reserved;
    uint8_t text[];
} lm;

typedef struct {
    uint8_t block[65504];
} lk;

static const struct catalog_entry catalog[] = {
    {.name = "l.fixed", .layout = "lf", .external = 0},
    {.name = "l.tail", .layout = "lt", .external = 0, .tail_max = 16375, .tail = "records", .tail_count = "count"},
    {.name = "l.elements", .layout = "lm", .external = 0, .tail_max = 70000, .tail = "text", .tail_count = "count"},
    {.name = "l.exact", .layout = "lk", .external = 0},
};
