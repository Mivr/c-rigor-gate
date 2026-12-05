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
    uint32_t;
    uint32_t value;
} ld;

typedef struct {
    uint32_t (value);
} lp;

static const struct catalog_entry catalog[] = {
    {.name = "d.missing", .layout = "ld", .external = 0},
    {.name = "d.parenthesis", .layout = "lp", .external = 0},
};
