#ifndef RIGOR_SCAN_STORE_TRACKER_H
#define RIGOR_SCAN_STORE_TRACKER_H

#include "fact_list.h"
#include "tokens.h"

enum store_scope { STORE_FILE, STORE_AGGREGATE, STORE_OTHER };

struct store_declaration {
    size_t first_entry;
    unsigned first;
    bool function;
    bool equals;
    bool aggregate;
};

struct store_tracker {
    struct names *names;
    struct list frames;
    struct list entries;
    enum store_scope scope;
    struct store_declaration current;
    long parentheses;
    long brackets;
    unsigned previous;
    bool is_pending;
    struct fact pending;
    struct list found;
};

void store_tracker_feed(struct store_tracker *tracker, struct token token, struct place place);

#endif
