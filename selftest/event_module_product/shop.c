#include "selftest/scratch_events/shop.h"

static const ev_field shop_placed_fields[] = {
    {"order", EV_U64, EV_PLAIN, offsetof(shop_placed, order), 1, 0, 0, 0},
    {"total", EV_I64, EV_PLAIN, offsetof(shop_placed, total), 1, 1, -100, 100},
};

static const ev_field shop_taken_fields[] = {
    {"order", EV_U64, EV_PLAIN, offsetof(shop_taken, order), 1, 0, 0, 0},
};

const ev_entry shop_placed_entry = {"orders.placed", EV_EXTERNAL, EV_CONSUMED, sizeof(shop_placed),
                                     shop_placed_fields, 2, EV_TAIL_NONE, 0, 0, NULL, 0};

const ev_entry shop_taken_entry = {"orders.taken", EV_INTERNAL, EV_CONSUMED, sizeof(shop_taken),
                                    shop_taken_fields, 1, EV_TAIL_NONE, 0, 0, NULL, 0};

static const ev_entry *const shop_entries[] = {&shop_placed_entry, &shop_taken_entry};

const ev_catalog shop_catalog = {"shop.orders", 1, shop_entries, 2, NULL, 0};
