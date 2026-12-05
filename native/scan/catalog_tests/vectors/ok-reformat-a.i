# 1 "people.h"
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
    uint16_t name_length;
    uint8_t kind;
    uint8_t reserved;
    uint8_t name[];
} people_added;

struct people_removed {
    uint64_t when;
    uint32_t person;
    uint32_t reserved;
};

static const struct catalog_entry people_catalog[] = {
    {.name = "people.added", .layout = "people_added", .external = 1, .tail_max = 200, .tail = "text", .tail_count = "name_length", .ranges = {{"kind", 1, 4}}},
    {.name = "people.removed", .layout = "people_removed", .external = 0},
};
