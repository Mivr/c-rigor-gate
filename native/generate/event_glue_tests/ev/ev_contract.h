#ifndef EVENT_GLUE_TESTS_EV_EV_CONTRACT_H
#define EVENT_GLUE_TESTS_EV_EV_CONTRACT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { EV_SCOPE_KINDS = 4096, EV_SCOPE_SLOT = 14, EV_NO_KIND = 0xFFFF };

typedef struct {
    uint32_t len;
    uint16_t kind;
    uint16_t reserved;
    uint64_t seq;
    uint64_t cause;
    int64_t time_us;
} ev_head;

typedef struct {
    const unsigned char *bytes;
    uint32_t len;
    uint32_t reserved;
} ev_bytes;

typedef struct {
    const void *state;
    uint32_t bytes;
    uint32_t reserved;
} ev_view_read;

typedef struct ev_view ev_view;
typedef struct ev_out ev_out;

typedef unsigned char *(*ev_reserve_fn)(ev_out *out, uint16_t kind, uint32_t len);
typedef void (*ev_commit_fn)(ev_out *out);

struct ev_view {
    const ev_view_read *reads;
    const uint16_t *slots;
    uint32_t read_count;
    uint16_t slot_count;
    uint16_t reserved;
};

struct ev_out {
    ev_reserve_fn reserve;
    ev_commit_fn commit;
    void *host;
};

typedef void (*ev_handle_fn)(const ev_view *view, const ev_head *head, const unsigned char *payload, ev_out *out);
typedef void (*ev_fold_fn)(void *state, const ev_head *head, const unsigned char *payload);

static inline unsigned char *ev_reserve(ev_out *out, uint16_t kind, uint32_t len)
{
    return out->reserve(out, kind, len);
}

static inline void ev_commit(ev_out *out)
{
    out->commit(out);
}

static inline const void *ev_view_state(const ev_view *view, uint32_t index, uint32_t bytes)
{
    if (index >= view->read_count || view->reads[index].bytes != bytes) {
        return NULL;
    }
    return view->reads[index].state;
}

static inline uint16_t ev_view_kind(const ev_view *view, uint16_t index)
{
    if (index >= view->slot_count) {
        return EV_NO_KIND;
    }
    return view->slots[index];
}

typedef struct {
    const char *name;
    uint32_t fixed_bytes;
} ev_entry;

typedef struct {
    uint16_t kind;
    uint16_t most;
    const ev_entry *entry;
} ev_emit;

typedef struct {
    uint16_t kind;
    uint32_t least;
    const ev_entry *entry;
    ev_handle_fn handle;
    const ev_emit *emits;
    uint16_t emit_count;
} ev_handler;

typedef struct {
    uint16_t kind;
    uint32_t least;
    const ev_entry *entry;
    ev_fold_fn fold;
} ev_fold;

typedef struct {
    const char *selector;
    uint32_t bytes;
} ev_read;

typedef struct {
    const char *name;
    uint32_t offset;
    uint32_t bytes;
    const ev_fold *folds;
    uint16_t fold_count;
} ev_selector;

typedef struct {
    const char *name;
    const ev_handler *handlers;
    uint16_t handler_count;
    const ev_read *reads;
    uint16_t read_count;
    const ev_selector *selectors;
    uint16_t selector_count;
    const ev_entry *const *slots;
    uint16_t slot_count;
    uint32_t state_bytes;
    uint32_t scratch_bytes;
} ev_module;

typedef struct {
    uint64_t starts;
} ev_started;

extern const ev_entry ev_rt_started_entry;

#endif
