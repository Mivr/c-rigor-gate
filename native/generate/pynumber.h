#ifndef RIGOR_PYNUMBER_H
#define RIGOR_PYNUMBER_H

#include "pyaccess.h"

enum pynumber_order { PYNUMBER_LESS, PYNUMBER_EQUAL, PYNUMBER_GREATER, PYNUMBER_UNORDERED };

enum pynumber_phase { PYNUMBER_INTEGERS, PYNUMBER_FLOATS, PYNUMBER_OBJECTS };

struct pynumber_sum {
    struct json_value *total;
    double compensation;
    enum pynumber_phase phase;
};

enum pynumber_order pynumber_compare(const struct json_value *left, const struct json_value *right);
bool pynumber_add(struct pyaccess access, const struct json_value *left, const struct json_value *right, struct json_value **sum);
void pynumber_sum_start(struct arena *arena, struct pynumber_sum *sum);
bool pynumber_sum_add(struct pyaccess access, struct pynumber_sum *sum, const struct json_value *item);
struct json_value *pynumber_sum_finish(struct arena *arena, const struct pynumber_sum *sum);

#endif
