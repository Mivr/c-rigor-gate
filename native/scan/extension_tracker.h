#ifndef RIGOR_SCAN_EXTENSION_TRACKER_H
#define RIGOR_SCAN_EXTENSION_TRACKER_H

#include "fact_list.h"
#include "tokens.h"

struct extension_tracker {
    struct names *names;
    struct arena *arena;
    struct list *facts;
    struct list *gate_facts;
    unsigned behind[4];
    bool pending;
    struct place place;
};

void extension_tracker_feed(struct extension_tracker *tracker, struct token token, bool gate, const struct place *place);

#endif
