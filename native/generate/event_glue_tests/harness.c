#include "counts/counter_glue.h"
#include "counts/counter_probe.h"

#include <stdio.h>
#include <string.h>

enum { AREA_BYTES = 64, ANSWER_KIND = 777, PEER_KIND = 900, TAIL_BYTES = 5 };

typedef struct {
    ev_out out;
    uint16_t kind;
    uint32_t length;
    uint32_t commits;
    unsigned char area[AREA_BYTES];
} fake_out;

static unsigned char *fake_reserve(ev_out *out, uint16_t kind, uint32_t len)
{
    fake_out *fake = out->host;
    fake->kind = kind;
    fake->length = len;
    return len <= AREA_BYTES ? fake->area : NULL;
}

static void fake_commit(ev_out *out)
{
    fake_out *fake = out->host;
    fake->commits++;
}

static void fake_start(fake_out *fake)
{
    memset(fake, 0, sizeof *fake);
    fake->out = (ev_out){.reserve = fake_reserve, .commit = fake_commit, .host = fake};
}

static bool add_row(const ev_handler *row)
{
    bool add = row->kind == 1 * EV_SCOPE_KINDS && row->least == sizeof(counts_add) && row->entry == &counts_add_entry;
    bool emits = row->emit_count == 7 && row->emits[1].most == 2 && row->emits[3].entry == NULL;
    return add && emits;
}

static bool peer_rows(const ev_handler *row)
{
    bool peers = row->emits[4].kind == EV_SCOPE_SLOT * EV_SCOPE_KINDS + 2 && row->emits[6].kind == EV_SCOPE_SLOT * EV_SCOPE_KINDS + 4;
    return peers && row->emits[5].most == 2 && row->emits[6].most == 2 && row->emits[6].entry == NULL;
}

static bool handler_rows(void)
{
    const ev_handler *row = &counter_module.handlers[0];
    bool slots = row->emits[2].kind == EV_SCOPE_SLOT * EV_SCOPE_KINDS && row->emits[3].kind == EV_SCOPE_SLOT * EV_SCOPE_KINDS + 1;
    bool started = counter_module.handlers[1].kind == 1 && counter_module.handlers[1].emit_count == 0;
    return add_row(row) && slots && peer_rows(row) && started && counter_module.handler_count == 2;
}

static bool descriptor_counts(void)
{
    bool sizes = counter_module.state_bytes == sizeof(counter_state) && counter_module.scratch_bytes == sizeof(counter_scratch);
    return sizes && counter_module.read_count == 3 && counter_module.selector_count == 3 && counter_module.slot_count == 6;
}

static bool descriptor(void)
{
    bool slots = counter_module.slots[0] == &roll_present_entry && counter_module.slots[1] == NULL && counter_module.slots[5] == NULL;
    bool selector = counter_module.selectors[2].offset == offsetof(counter_state, spare) && counter_module.selectors[2].fold_count == 0;
    return descriptor_counts() && slots && selector && strcmp(counter_module.name, "counts.counter") == 0;
}

static bool handler_call(void)
{
    fake_out fake;
    counter_totals totals = {.total = {40}};
    counter_book spare = {.seen = 0};
    ev_view_read reads[] = {{.state = &spare, .bytes = sizeof spare}, {.state = &totals, .bytes = sizeof totals}};
    ev_view view = {.reads = reads, .read_count = 2};
    counts_add event = {.ticket = 9, .counter = 3, .amount = 2};
    counts_added added;
    unsigned char payload[sizeof event];
    fake_start(&fake);
    memcpy(payload, &event, sizeof event);
    counter_module.handlers[0].handle(&view, &(ev_head){.len = sizeof event}, payload, &fake.out);
    memcpy(&added, fake.area, sizeof added);
    bool kind = fake.kind == 1 * EV_SCOPE_KINDS + 1 && fake.length == sizeof added && fake.commits == 1;
    return counter_seen.ticket == 9 && kind && added.total == 42 && added.counter == 3;
}

static bool fold_tail(void)
{
    counter_state state = {.totals = {.changes = 0}};
    unsigned char payload[sizeof(counts_add) + 3] = {0};
    ev_head head = {.len = sizeof payload};
    counter_module.selectors[0].folds[1].fold(&state.totals, &head, payload);
    bool tail = counter_seen.tail_length == 3 && counter_seen.tail_start == payload + sizeof(counts_add);
    return tail && state.totals.changes == 1;
}

static bool emit_tail(void)
{
    fake_out fake;
    roll_present event = {.starts = 7};
    fake_start(&fake);
    unsigned char *tail = counter_emit_roll_present(&fake.out, &event, TAIL_BYTES);
    bool first = tail == fake.area + sizeof event && fake.length == sizeof event + TAIL_BYTES && fake.commits == 0;
    bool slot = fake.kind == EV_SCOPE_SLOT * EV_SCOPE_KINDS;
    unsigned char *none = counter_emit_roll_present(&fake.out, &event, UINT32_MAX - 3);
    return first && slot && none == NULL && fake.length == UINT32_MAX;
}

static bool emit_plain(void)
{
    fake_out fake;
    counts_refused event = {.ticket = 5, .reason = 2};
    counts_refused copied;
    fake_start(&fake);
    bool sent = counter_emit_refused(&fake.out, &event);
    memcpy(&copied, fake.area, sizeof copied);
    bool kind = fake.kind == 1 * EV_SCOPE_KINDS + 2 && fake.length == sizeof event && fake.commits == 1;
    return sent && kind && copied.ticket == 5 && copied.reason == 2;
}

static bool emit_open_slot(void)
{
    fake_out fake;
    uint16_t slots[] = {EV_SCOPE_KINDS, ANSWER_KIND};
    ev_view view = {.slots = slots, .slot_count = 2};
    ev_view short_view = {.slots = slots, .slot_count = 1};
    fake_start(&fake);
    unsigned char *payload = counter_emit_answer(&fake.out, &view, TAIL_BYTES);
    bool answer = payload == fake.area && fake.kind == ANSWER_KIND && fake.length == TAIL_BYTES;
    (void)counter_emit_answer(&fake.out, &short_view, TAIL_BYTES);
    return answer && fake.kind == EV_NO_KIND;
}

static bool slot_bound(void)
{
    uint16_t slots[] = {EV_SCOPE_KINDS, ANSWER_KIND};
    ev_view view = {.slots = slots, .slot_count = 2};
    ev_view short_view = {.slots = slots, .slot_count = 1};
    bool bound = counter_roll_present_bound(&view) && counter_answer_bound(&view);
    return bound && counter_roll_present_bound(&short_view) && !counter_answer_bound(&short_view);
}

static bool peers_bound(void)
{
    uint16_t slots[] = {EV_SCOPE_KINDS, ANSWER_KIND, PEER_KIND, EV_NO_KIND, PEER_KIND + 2, PEER_KIND + 3};
    ev_view view = {.slots = slots, .slot_count = 6};
    bool bound = counter_peers_bound(&view, 0) && counter_peers_bound(&view, 2);
    bool unbound = !counter_peers_bound(&view, 1);
    return bound && unbound && !counter_peers_bound(&view, 3) && !counter_peers_bound(&view, UINT32_MAX);
}

static bool last_bound(void)
{
    uint16_t slots[] = {EV_SCOPE_KINDS, ANSWER_KIND, PEER_KIND, PEER_KIND + 1, PEER_KIND + 2, EV_NO_KIND};
    ev_view view = {.slots = slots, .slot_count = 6};
    slots[5] = EV_NO_KIND;
    bool unbound = !counter_last_bound(&view);
    slots[5] = ANSWER_KIND + 1;
    bool bound = counter_last_bound(&view);
    view.slot_count = 5;
    return unbound && bound && !counter_last_bound(&view);
}

static uint32_t peers_sent(fake_out *fake, const uint32_t *plan, uint32_t count)
{
    uint16_t slots[] = {EV_SCOPE_KINDS, ANSWER_KIND, PEER_KIND, EV_NO_KIND, PEER_KIND + 2, PEER_KIND + 3};
    ev_view view = {.slots = slots, .slot_count = 6};
    counts_add event = {.ticket = 1};
    unsigned char payload[sizeof event];
    fake_start(fake);
    memcpy(payload, &event, sizeof event);
    memcpy(counter_seen.peer_plan, plan, count * sizeof *plan);
    counter_seen.peer_count = count;
    counter_module.handlers[0].handle(&view, &(ev_head){.len = sizeof event}, payload, &fake->out);
    counter_seen.peer_count = 0;
    return counter_seen.peer_sent;
}

static bool peers_emit(void)
{
    static const uint32_t third[] = {2};
    static const uint32_t unbound[] = {1};
    static const uint32_t outside[] = {3, UINT32_MAX};
    fake_out fake;
    bool sent = peers_sent(&fake, third, 1) == 1 && fake.kind == PEER_KIND + 2 && fake.length == 1;
    bool none = peers_sent(&fake, unbound, 1) == 1 && fake.kind == EV_NO_KIND;
    bool refused = peers_sent(&fake, outside, 2) == 0 && fake.kind == 1 * EV_SCOPE_KINDS + 1;
    return sent && none && refused && fake.length == sizeof(counts_added);
}

static bool peers_most(void)
{
    static const uint32_t spread[] = {0, 2, 0, 2};
    static const uint32_t refused[] = {7, 0, 0, 0};
    fake_out fake;
    bool total = peers_sent(&fake, spread, 4) == 2 && peers_sent(&fake, spread + 2, 2) == 2 && peers_sent(&fake, refused, 4) == 2;
    uint16_t slots[] = {EV_SCOPE_KINDS, ANSWER_KIND, PEER_KIND};
    ev_view view = {.slots = slots, .slot_count = 3};
    fake_start(&fake);
    return total && counter_peers_emit(&fake.out, &view, 0, 1) == NULL && fake.length == 0;
}

static bool read_rows(void)
{
    counter_book book = {.seen = 4};
    counter_book spare = {.seen = 5};
    counter_totals totals = {.changes = 1};
    ev_view_read rows[] = {{.state = &spare, .bytes = sizeof spare}, {.state = &totals, .bytes = sizeof totals}, {.state = &book, .bytes = sizeof book}};
    ev_view view = {.reads = rows, .read_count = 3};
    bool found = counter_read_spare(&view) == &spare && counter_read_totals(&view) == &totals && counter_read_book(&view) == &book;
    bool named = strcmp(counter_module.reads[0].selector, "counts.spare") == 0 && strcmp(counter_module.reads[2].selector, "counts.book") == 0;
    return found && named;
}

static bool read_sizes(void)
{
    counter_book book = {.seen = 4};
    ev_view_read rows[] = {{.state = &book, .bytes = sizeof book}, {.state = &book, .bytes = sizeof book}};
    ev_view view = {.reads = rows, .read_count = 2};
    return counter_read_totals(&view) == NULL && counter_read_book(&view) == NULL && counter_read_spare(&view) == &book;
}

static bool started(void)
{
    fake_out fake;
    ev_started event = {.starts = 3};
    unsigned char payload[sizeof event];
    fake_start(&fake);
    memcpy(payload, &event, sizeof event);
    counter_module.handlers[1].handle(&(ev_view){.read_count = 0}, &(ev_head){.len = sizeof event}, payload, &fake.out);
    return counter_seen.starts == 3 && fake.commits == 0;
}

typedef struct {
    const char *name;
    bool (*check)(void);
} harness_case;

int main(void)
{
    static const harness_case cases[] = {
        {"handler-rows", handler_rows}, {"descriptor", descriptor}, {"handler-call", handler_call}, {"fold-tail", fold_tail},
        {"emit-tail", emit_tail},       {"emit-plain", emit_plain}, {"emit-open-slot", emit_open_slot}, {"slot-bound", slot_bound},
        {"peers-bound", peers_bound},   {"last-bound", last_bound}, {"peers-emit", peers_emit}, {"peers-most", peers_most},
        {"read-rows", read_rows},       {"read-sizes", read_sizes}, {"started", started},
    };
    size_t count = sizeof cases / sizeof cases[0];
    int failed = 0;
    printf("1..%zu\n", count);
    for (size_t i = 0; i < count; i++) {
        bool passed = cases[i].check();
        failed += passed ? 0 : 1;
        printf("%s %zu - %s\n", passed ? "ok" : "not ok", i + 1, cases[i].name);
    }
    return failed == 0 ? 0 : 1;
}
