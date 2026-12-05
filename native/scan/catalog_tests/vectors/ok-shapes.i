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
    const char *tail;
    const char *tail_record;
    const char *tail_count;
};

typedef struct shape {
    int64_t low;
    uint64_t high;
    uint16_t grid[2][3];
    uint8_t count;
    uint8_t reserved[3];
    _Static_assert(sizeof(uint16_t) == 2, "two bytes");
    int32_t points[][2];
} shape;

struct flat {
    uint8_t first, second;
    int16_t third;
};

typedef struct {
    uint32_t left;
    uint16_t right;
    uint16_t spare;
} pair;

struct listing {
    uint64_t when;
    uint16_t count;
    uint16_t reserved[3];
    pair pairs[];
};

struct pair_tag {
    uint64_t value;
};

struct tagged_listing {
    uint32_t count;
    uint32_t reserved;
    struct pair_tag items[];
};

struct note {
    uint32_t person;
    uint16_t length;
    uint16_t reserved;
    uint8_t text[];
};

static const struct catalog_entry catalog[] = {
    {.name = "s.by_typedef", .layout = "shape", .external = 1, .tail_max = (0x10u), .tail = "records", .tail_count = "count",
     .ranges = {{"low", -9223372036854775807, 9223372036854775807}}},
    {.name = "s.by_tag", .layout = "flat", .external = 0, .ranges = {{"third", -32768, 32767}}},
    {.name = "s.records", .layout = "listing", .external = 0, .tail_max = 100, .tail = "records", .tail_record = "pair", .tail_count = "count"},
    {.name = "s.tagged_records", .layout = "tagged_listing", .external = 0, .tail_max = 8, .tail = "records", .tail_record = "pair_tag", .tail_count = "count"},
    {.name = "s.text", .layout = "note", .external = 1, .tail_max = 500, .tail = "text", .tail_count = "length"},
};
