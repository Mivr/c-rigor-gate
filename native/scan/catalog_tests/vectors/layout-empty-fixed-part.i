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
    _Static_assert(1, "nothing");
} lo;

static const struct catalog_entry catalog[] = {
    {.name = "e.empty", .layout = "lo", .external = 0},
};
