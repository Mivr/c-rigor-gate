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

struct __attribute__((packed)) la {
    uint8_t kind;
    uint32_t value;
};

typedef struct {
    uint32_t value __attribute__((aligned(8)));
    uint32_t more;
} lb;

static const struct catalog_entry catalog[] = {
    {.name = "a.packed", .layout = "la", .external = 0},
    {.name = "a.aligned", .layout = "lb", .external = 0},
};
