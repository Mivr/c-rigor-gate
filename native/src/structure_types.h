#ifndef RIGOR_STRUCTURE_TYPES_H
#define RIGOR_STRUCTURE_TYPES_H

#include "structure_model.h"

bool structure_type_variadic(struct structure_model *model, struct text type, bool *variadic);
bool structure_type_wild(struct structure_model *model, struct text type, bool *wild);
bool structure_type_compatible(struct structure_model *model, const struct text *left, const struct text *right, bool *compatible);

#endif
