#ifndef RIGOR_SCAN_CAST_CLASSES_H
#define RIGOR_SCAN_CAST_CLASSES_H

#include "c_types.h"

const char *pointer_cast_class(struct c_types *types, const struct node *cast, const struct node *source);
const char *integer_cast_class(struct c_types *types, const struct node *cast, const struct node *source);

#endif
