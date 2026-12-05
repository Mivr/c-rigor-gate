#ifndef RIGOR_SCAN_FUNCTION_MEASURE_H
#define RIGOR_SCAN_FUNCTION_MEASURE_H

#include "conversions.h"

struct function_measure {
    struct unit_scan *scan;
    struct conversions conversions;
    struct id_map call_index;
    struct list calls;
    struct json_value *indirect;
    struct json_value *references;
    const struct unit_file *home;
    bool foreign;
    long long cyclomatic;
    long long statements;
    long long nesting;
};

void function_measure_run(struct function_measure *measure, struct unit_scan *scan, struct node *body);
void measure_call(struct function_measure *measure, struct node *node);
void measure_cleanup(struct function_measure *measure, const struct node *node);
void measure_reference(struct function_measure *measure, const struct node *node);
struct json_value *measure_calls_json(const struct function_measure *measure);

#endif
