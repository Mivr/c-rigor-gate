# 1 "events.h"
# 1 "/usr/include/stdint.h" 1 3 4
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;
# 3 "events.h" 2
struct catalog_entry {
    const char *name;
    const char *layout;
    int external;
};
typedef uint8_t byte;
typedef const uint16_t constant_half;
void consume(uint8_t value, uint32_t *place);
uint32_t convert(uint64_t value);
static const uint8_t first_kind = (uint8_t)1;
_Static_assert(sizeof(uint8_t) == 1, "one byte");
_Static_assert(_Alignof(uint32_t) == 4, "four");
static inline uint32_t widen(uint16_t value) { return (uint32_t)value + __builtin_offsetof(struct { uint16_t a; uint16_t b; }, b); }

typedef struct {
    uint8_t kind;
    uint8_t reserved;
    uint16_t length;
} plain;

static const struct catalog_entry catalog[] = {
    {.name = "u.plain", .layout = "plain", .external = 0},
};
