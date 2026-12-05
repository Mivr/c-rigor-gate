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
    const uint32_t value;
} lq;

typedef struct {
    uint32_t volatile value;
} lv;

static const struct catalog_entry catalog[] = {
    {.name = "q.const", .layout = "lq", .external = 0},
    {.name = "q.volatile", .layout = "lv", .external = 0},
};
