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

union lu {
    uint32_t word;
    uint8_t bytes[4];
};

static const struct catalog_entry catalog[] = {
    {.name = "u.union", .layout = "lu", .external = 0},
};
