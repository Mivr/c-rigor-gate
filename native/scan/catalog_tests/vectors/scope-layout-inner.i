struct kr {
    uint32_t value;
};

int old_style(pointer)
struct kr {
    uint64_t value;
} *pointer;
{
    return 0;
}

int only_old(pointer)
struct only_kr {
    uint32_t value;
} *pointer;
{
    return 0;
}

typedef struct {
    uint32_t value;
} in_body;

void body(void)
{
    typedef struct {
        uint64_t value;
    } in_body;
    struct hidden {
        uint32_t value;
    };
}

struct outer {
    uint32_t value;
};

static const struct catalog_entry catalog[] = {
    {.name = "k.both", .layout = "kr", .external = 0},
    {.name = "k.only", .layout = "only_kr", .external = 0},
    {.name = "k.body", .layout = "in_body", .external = 0},
    {.name = "k.hidden", .layout = "hidden", .external = 0},
    {.name = "k.plain", .layout = "outer", .external = 0},
};
