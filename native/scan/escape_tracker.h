#ifndef RIGOR_SCAN_ESCAPE_TRACKER_H
#define RIGOR_SCAN_ESCAPE_TRACKER_H

#include "fact_list.h"
#include "names.h"
#include "tokens.h"

struct escape_tracker {
    struct names *names;
    long depth;
    struct list head;
    struct list body;
    bool function;
    struct list found;
};

void escape_tracker_feed(struct escape_tracker *tracker, struct token token, struct place place);

#endif
