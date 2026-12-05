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

enum { count = 4 };

typedef struct {
    uint32_t values[count];
} lm;

typedef struct {
    uint32_t values[2 * 2];
} lx;

typedef struct {
    uint32_t values[0];
    uint32_t more;
} lz;

typedef struct {
    uint32_t more;
    uint8_t rows[4][];
} lt;

static const struct catalog_entry catalog[] = {
    {.name = "s.name", .layout = "lm", .external = 0},
    {.name = "s.expression", .layout = "lx", .external = 0},
    {.name = "s.zero", .layout = "lz", .external = 0},
    {.name = "s.late", .layout = "lt", .external = 0, .tail_max = 4},
};
