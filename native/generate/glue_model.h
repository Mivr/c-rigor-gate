#ifndef RIGOR_GLUE_MODEL_H
#define RIGOR_GLUE_MODEL_H

#include "work.h"

enum glue_tail { GLUE_TAIL_NONE, GLUE_TAIL_TEXT, GLUE_TAIL_RECORDS };

struct glue_entry {
    struct text name;
    struct text object;
    struct text layout;
    long long fixed_bytes;
    enum glue_tail tail;
    bool has_kind;
    long long scope;
    long long index;
};

struct glue_slot {
    struct text name;
    const struct glue_entry *entry;
    size_t position;
    size_t length;
};

struct glue_use {
    const struct glue_entry *entry;
    const struct glue_slot *slot;
    size_t slot_index;
};

struct glue_emit {
    struct glue_use use;
    long long most;
};

struct glue_handler {
    struct glue_use use;
    struct list emits;
};

struct glue_selector {
    struct text name;
    struct text member;
    struct text type;
    struct list folds;
};

struct glue_read {
    struct text selector;
    struct text type;
    struct text word;
};

struct glue_module {
    struct work work;
    struct text name;
    struct text prefix;
    struct text state;
    struct text scratch;
    struct text header;
    struct list includes;
    struct list entries;
    struct list slots;
    size_t slot_positions;
    struct list handlers;
    struct list selectors;
    struct list reads;
};

#endif
