#ifndef RIGOR_CHECK_CLASSES_H
#define RIGOR_CHECK_CLASSES_H

#include "verdict.h"

struct check_entry {
    struct text key;
    struct text kind;
    struct text applies;
    const struct json_value *nothing;
    struct json_value *classes;
    struct json_value *scoped;
};

struct check_table {
    struct check_entry *entries;
    size_t count;
};

bool check_classes_parse(struct pyaccess access, struct text bytes, const struct gate_order *order, struct check_table *table);
const char *check_classes_label(struct text kind);
bool check_classes_is_class_id(struct text value);
int check_classes_strength(struct text label);
const char *check_classes_scoped_problem(const struct json_value *scoped, const struct json_value *classes, const char *label, struct text *where);

#endif
