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

typedef struct shape {
    int64_t low;
    uint64_t high;
    uint16_t grid[2][3];
    uint8_t reserved[4];
    _Static_assert(sizeof(uint16_t) == 2, "two bytes");
    int32_t points[][2];
} shape;

struct flat {
    uint8_t first, second;
    int16_t third;
};

static const struct catalog_entry catalog[] = {
    {.name = "s.by_typedef", .layout = "shape", .external = 1, .tail_max = (0x10u),
     .ranges = {{"low", -9223372036854775807, 9223372036854775807}}},
    {.name = "s.by_tag", .layout = "flat", .external = 0, .ranges = {{"third", -32768, 32767}}},
};
