#ifndef RIGOR_SCAN_ATTRIBUTE_TRACKER_H
#define RIGOR_SCAN_ATTRIBUTE_TRACKER_H

#include "tokens.h"

enum attribute_mode { ATTRIBUTE_OUTSIDE, ATTRIBUTE_KEYWORD, ATTRIBUTE_PARENTHESES, ATTRIBUTE_BRACKETS };

struct attribute_tracker {
    const struct names *names;
    enum attribute_mode mode;
    long depth;
    unsigned previous;
};

bool attribute_tracker_feed(struct attribute_tracker *tracker, struct token token);

#endif
