#include "selftest/scratch_catalog/base.h"

typedef struct {
    uint64_t order;
    int64_t total;
} shop_placed;

static const ev_field shop_placed_fields[] = {
    {"order", EV_U64, EV_PLAIN, offsetof(shop_placed, order), 1, 0, 0, 0},
    {"total", EV_I64, EV_PLAIN, offsetof(shop_placed, total), 1, 1, -100, 100},
};

static const ev_entry shop_placed_entry = {"orders.placed", EV_EXTERNAL, EV_CONSUMED, sizeof(shop_placed), shop_placed_fields, 2};

static const ev_entry *const shop_entries[] = {&shop_placed_entry};

static const ev_catalog *const shop_libraries[] = {&base_catalog};

const ev_catalog shop_catalog = {"shop.orders", 1, shop_entries, 1, shop_libraries, 1};
