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

struct inner {
    uint32_t value;
};

typedef struct {
    struct inner inner;
} ln;

typedef struct {
    enum { red, green } colour;
    uint32_t reserved;
} le;

static const struct catalog_entry catalog[] = {
    {.name = "n.struct", .layout = "ln", .external = 0},
    {.name = "n.enum", .layout = "le", .external = 0},
};
