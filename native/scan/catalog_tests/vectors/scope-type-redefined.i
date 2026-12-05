# 1 "events.h"
# 1 "/usr/include/stdint.h" 1 3 4
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
# 3 "events.h" 2
typedef unsigned long long uint8_t;
typedef unsigned char narrow, uint16_t;
typedef long *int32_t;
struct box {
    char uint32_t;
};

typedef struct {
    uint8_t kind;
    uint8_t reserved[3];
} plain;

static const struct catalog_entry catalog[] = {
    {.name = "r.plain", .layout = "plain", .external = 0},
};
