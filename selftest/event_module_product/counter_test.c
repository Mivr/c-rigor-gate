#include "ctest/ctest.h"
#include "selftest/scratch_events/counter_glue.h"

static void t_folds(ctest_t *t) {
    counter_seen seen = {0, 0};
    ev_head head = {16, 0, 0, 1, 0, 0};
    shop_placed placed = {7, 5};
    counter_seen_on_orders_placed(&seen, &head, &placed);
    CHECK_EQ_I64(t, (int64_t)seen.orders, 1);
    CHECK_EQ_I64(t, seen.total, 5);
}

static void t_tables(ctest_t *t) {
    CHECK_EQ_I64(t, counter_module.handler_count, 1);
    CHECK_EQ_I64(t, counter_module.selector_count, 1);
    CHECK_EQ_I64(t, counter_module.read_count, 1);
}

CTEST_SUITE("counter",
    { "folds", t_folds },
    { "tables", t_tables })
