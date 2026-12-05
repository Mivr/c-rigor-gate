#ifndef RIGOR_REGEX_NODE_H
#define RIGOR_REGEX_NODE_H

#include "regex.h"

enum regex_kind { REGEX_CLASS, REGEX_SEQUENCE, REGEX_CHOICE, REGEX_REPEAT, REGEX_END, REGEX_START, REGEX_BOUNDARY, REGEX_GROUP,
                  REGEX_BEHIND };

enum regex_category { REGEX_WORD = 1, REGEX_SPACE = 2, REGEX_DIGIT = 4 };

struct regex_range {
    unsigned long low;
    unsigned long high;
};

struct regex_node {
    enum regex_kind kind;
    bool negated;
    bool lazy;
    unsigned categories;
    struct regex_range *ranges;
    size_t range_count;
    struct regex_node **children;
    size_t child_count;
    size_t child_capacity;
    size_t minimum;
    size_t maximum;
    size_t group;
    const struct regex_first *first;
    const struct regex_first *after;
};

struct regex_first {
    unsigned char bits[32];
    bool other;
    bool nullable;
};

bool regex_class_has(const struct regex_node *node, unsigned long code_point);
bool regex_is_word(unsigned long code_point);

#endif
