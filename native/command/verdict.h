#ifndef RIGOR_VERDICT_H
#define RIGOR_VERDICT_H

#include "pyaccess.h"

struct gate_order {
    struct text *items;
    size_t count;
};

struct gate_documents {
    const struct gate_order *order;
    struct json_value **items;
};

bool verdict_parse_order(struct pyaccess access, struct text data, struct gate_order *order);
bool verdict_load_results(struct pyaccess access, const char *directory, const struct gate_order *order, struct gate_documents *documents);
struct check_table;

bool verdict_core(struct pyaccess access, const struct gate_documents *documents, const struct check_table *table, struct json_value **core);
bool verdict_passes(const struct json_value *core);

#endif
