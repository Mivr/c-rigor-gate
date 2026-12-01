#ifndef RIGOR_SCAN_MACRO_SHAPE_H
#define RIGOR_SCAN_MACRO_SHAPE_H

#include "names.h"

bool macro_shape_is_allowed(struct names *names, struct text rest);
bool macro_parameters_close(struct text rest);
bool macro_can_make_a_name(struct names *names, struct text rest);

#endif
