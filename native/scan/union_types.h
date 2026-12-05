#ifndef RIGOR_SCAN_UNION_TYPES_H
#define RIGOR_SCAN_UNION_TYPES_H

#include "c_types.h"

bool union_functions(struct c_types *types, const struct node *node, struct type_set *held);
void tag_unions(struct node *record);

#endif
