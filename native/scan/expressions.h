#ifndef RIGOR_SCAN_EXPRESSIONS_H
#define RIGOR_SCAN_EXPRESSIONS_H

#include "ast_node.h"

struct literal {
    bool known;
    bool negative;
    bool huge;
    unsigned long long magnitude;
};

struct node *peel(struct node *expression);
struct node *peel_casts(struct node *expression);
const struct node *function_reference(const struct node *node);
bool is_null_constant(const struct node *node);
bool is_pointer_typed(const struct node *node);
struct literal literal_number(struct text digits);
struct literal literal_of(const struct node *node);
bool is_zero_or_one(const struct literal *literal);

#endif
