enum { ORDERS_SCOPE = 2, ORDERS_MEMO_MAX = 040, ORDERS_ITEMS_MAX = 0x10 };
enum { ORDERS_KIND_FIRST = 1, ORDERS_KIND_SECOND, ORDERS_KIND_LAST = ORDERS_KIND_SECOND + 2 };
typedef struct {
    uint32_t shelf;
    uint16_t slot;
    uint16_t reserved;
} orders_place;
typedef struct {
    uint64_t order;
    orders_place place;
    struct {
        int32_t amount;
        uint8_t kind;
        char code[3];
    } price;
    uint16_t memo_bytes;
    uint8_t reserved[6];
} orders_placed;
struct orders_dropped {
    int64_t when;
    uint32_t order;
    uint32_t reserved;
};
static const ev_field orders_placed_fields[] = {
    {.name = "order", .scalar = EV_U64, .offset = __builtin_offsetof(orders_placed, order), .count = 1},
    {.name = "place.shelf", .scalar = EV_U32, .offset = __builtin_offsetof(orders_placed, place.shelf), .count = 1, .bounded = 1, .low = 1,
     .high = ORDERS_ITEMS_MAX * 4 - 1},
    {.name = "place.slot", .scalar = EV_U16, .offset = __builtin_offsetof(orders_placed, place.slot), .count = 1},
    {.name = "place.reserved", .scalar = EV_U16, .role = EV_RESERVED, .offset = __builtin_offsetof(orders_placed, place.reserved), .count = 1},
    {.name = "price.amount", .scalar = EV_I32, .offset = __builtin_offsetof(orders_placed, price.amount), .count = 1, .bounded = 1,
     .low = -(1000 + 24), .high = (2147483647)},
    {.name = "price.kind", .scalar = EV_U8, .offset = __builtin_offsetof(orders_placed, price.kind), .count = 1, .bounded = 1,
     .low = ORDERS_KIND_FIRST, .high = ORDERS_KIND_LAST},
    {.name = "price.code", .scalar = EV_CHAR, .offset = __builtin_offsetof(orders_placed, price.code), .count = 3},
    {.name = "memo_bytes", .scalar = EV_U16, .role = EV_TAIL_PART, .offset = __builtin_offsetof(orders_placed, memo_bytes), .count = 1,
     .bounded = 1, .low = 0, .high = ORDERS_MEMO_MAX},
    {.name = "reserved", .scalar = EV_U8, .role = EV_RESERVED, .offset = __builtin_offsetof(orders_placed, reserved), .count = 6},
};
static const ev_field orders_dropped_fields[] = {
    {"when", EV_I64, EV_PLAIN, __builtin_offsetof(struct orders_dropped, when), 1, 1, (-9223372036854775807L - 1), 0x7fffffffffffffffLL},
    {"order", EV_U32, EV_PLAIN, __builtin_offsetof(struct orders_dropped, order), 1u, 0, 0, 0},
    {"reserved", EV_U32, EV_RESERVED, __builtin_offsetof(struct orders_dropped, reserved), 1UL},
};
const ev_entry orders_placed_entry = {
    .name = "orders.placed", .border = EV_INTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(orders_placed),
    .fields = orders_placed_fields, .field_count = sizeof orders_placed_fields / sizeof orders_placed_fields[0],
    .tail = EV_TAIL_TEXT, .tail_max_bytes = ORDERS_MEMO_MAX};
const ev_entry orders_dropped_entry = {
    "orders.dropped", EV_EXTERNAL, EV_RECORDED_ONLY, sizeof(struct orders_dropped), orders_dropped_fields,
    sizeof orders_dropped_fields / sizeof orders_dropped_fields[0], EV_TAIL_NONE, 0, 0, ((void*)0), 0,
};
static const ev_entry *const orders_entries[] = {&orders_placed_entry, &orders_dropped_entry};
const ev_catalog orders_catalog = {
    .name = "shop.orders",
    .scope = ORDERS_SCOPE,
    .entries = orders_entries,
    .entry_count = sizeof orders_entries / sizeof orders_entries[0],
};
