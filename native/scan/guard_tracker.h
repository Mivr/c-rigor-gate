#ifndef RIGOR_SCAN_GUARD_TRACKER_H
#define RIGOR_SCAN_GUARD_TRACKER_H

#include "declaration.h"
#include "fact_list.h"
#include "tokens.h"

struct guard_tracker {
    struct names *names;
    long depth;
    struct list head;
    bool opened_function;
    struct text function;
    unsigned previous;
    bool is_pending;
    struct fact pending;
    unsigned before_pending;
    struct list calls;
    struct list misuse;
};

void guard_tracker_feed(struct guard_tracker *tracker, struct token token, struct place place);
void guard_tracker_finish(struct guard_tracker *tracker);

#endif
