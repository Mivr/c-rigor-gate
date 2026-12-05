#ifndef RIGOR_SCAN_MACRO_FACTS_H
#define RIGOR_SCAN_MACRO_FACTS_H

#include "collector.h"
#include "entered_names.h"
#include "gate_headers.h"

struct macro_rules {
    const struct gate_headers *gate_headers;
    const struct list *prefixes;
    struct entered_names *entered;
    const struct collector *inert;
};

bool macro_facts(struct collector *collector, const struct macro_rules *rules, struct list *found);

#endif
