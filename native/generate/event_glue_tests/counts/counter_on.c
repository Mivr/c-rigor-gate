#include "counts/counter_glue.h"
#include "counts/counter_probe.h"

counter_probe counter_seen;

static void send_peers(const ev_view *view, ev_out *out)
{
    counter_seen.peer_sent = 0;
    for (uint32_t i = 0; i < counter_seen.peer_count && i < COUNTER_PEER_PLAN; i++) {
        counter_seen.peer_sent += counter_peers_emit(out, view, counter_seen.peer_plan[i], 1) != NULL ? 1u : 0u;
    }
}

void counter_on_add(const ev_view *view, const ev_head *head, const counts_add *event, ev_out *out)
{
    const counter_totals *totals = counter_read_totals(view);
    counts_added added = {.ticket = event->ticket, .total = event->amount, .counter = event->counter};
    (void)head;
    counter_seen.ticket = event->ticket;
    counter_seen.handled++;
    if (totals != NULL) {
        added.total += totals->total[0];
    }
    (void)counter_emit_added(out, &added);
    send_peers(view, out);
}

void counter_on_started(const ev_view *view, const ev_head *head, const ev_started *event, ev_out *out)
{
    (void)view;
    (void)head;
    (void)out;
    counter_seen.starts = event->starts;
}

void counter_totals_on_added(counter_totals *state, const ev_head *head, const counts_added *event)
{
    (void)head;
    state->total[0] = event->total;
    state->changes++;
}

void counter_totals_on_add(counter_totals *state, const ev_head *head, const counts_add *event, ev_bytes tail)
{
    (void)head;
    (void)event;
    state->changes++;
    counter_seen.tail_length = tail.len;
    counter_seen.tail_start = tail.bytes;
}
