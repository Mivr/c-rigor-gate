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
    unsigned int value;
} li;

typedef struct {
    char text[8];
} lc;

typedef struct {
    size_t length;
} ls;

static const struct catalog_entry catalog[] = {
    {.name = "w.int", .layout = "li", .external = 0},
    {.name = "w.char", .layout = "lc", .external = 0},
    {.name = "w.size", .layout = "ls", .external = 0},
};
