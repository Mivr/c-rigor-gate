typedef struct {
    uint32_t value;
} plain;

void setup(void)
{
    static const struct catalog_entry catalog[] = {
        {.name = "d.inner", .layout = "plain", .external = 0},
    };
    (void)catalog;
}
