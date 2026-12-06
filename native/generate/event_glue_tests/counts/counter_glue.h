#ifndef COUNTS_COUNTER_GLUE_H
#define COUNTS_COUNTER_GLUE_H

#include <stdbool.h>
#include <stdint.h>

#include "ev/ev_contract.h"
#include "counts/counts_catalog.h"
#include "counts/counter.h"

enum {
    COUNTER_SLOT_ROLL_PRESENT = EV_SCOPE_SLOT * EV_SCOPE_KINDS + 0,
    COUNTER_SLOT_ANSWER = EV_SCOPE_SLOT * EV_SCOPE_KINDS + 1,
    COUNTER_SLOT_PEERS = EV_SCOPE_SLOT * EV_SCOPE_KINDS + 2,
    COUNTER_SLOT_LAST = EV_SCOPE_SLOT * EV_SCOPE_KINDS + 5
};

extern const ev_module counter_module;

const counter_book *counter_read_spare(const ev_view *view);
const counter_totals *counter_read_totals(const ev_view *view);
const counter_book *counter_read_book(const ev_view *view);
bool counter_roll_present_bound(const ev_view *view);
bool counter_answer_bound(const ev_view *view);
bool counter_peers_bound(const ev_view *view, uint32_t index);
bool counter_last_bound(const ev_view *view);
bool counter_emit_added(ev_out *out, const counts_added *event);
bool counter_emit_refused(ev_out *out, const counts_refused *event);
unsigned char *counter_emit_roll_present(ev_out *out, const roll_present *event, uint32_t tail_bytes);
unsigned char *counter_emit_answer(ev_out *out, const ev_view *view, uint32_t bytes);
unsigned char *counter_peers_emit(ev_out *out, const ev_view *view, uint32_t index, uint32_t bytes);

void counter_on_add(const ev_view *view, const ev_head *head, const counts_add *event, ev_out *out);
void counter_on_started(const ev_view *view, const ev_head *head, const ev_started *event, ev_out *out);
void counter_totals_on_added(counter_totals *state, const ev_head *head, const counts_added *event);
void counter_totals_on_add(counter_totals *state, const ev_head *head, const counts_add *event, ev_bytes tail);

#endif
