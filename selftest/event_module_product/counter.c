#include "selftest/scratch_events/counter_glue.h"

void counter_on_orders_placed(const ev_view *view, const ev_head *head, const shop_placed *event, ev_out *out)
{
    const counter_seen *seen = counter_read_seen(view);
    shop_taken taken = {event->order};
    if (seen != NULL && head->len > 0) {
        (void)counter_emit_orders_taken(out, &taken);
    }
}

void counter_seen_on_orders_placed(counter_seen *state, const ev_head *head, const shop_placed *event)
{
    if (head->len > 0) {
        state->orders++;
        state->total += event->total;
    }
}
