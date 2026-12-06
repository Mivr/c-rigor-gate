#ifndef RIGOR_GLUE_STATE_H
#define RIGOR_GLUE_STATE_H

#include "glue_model.h"

bool glue_state_selector(struct glue_module *module, struct text spec);
bool glue_state_read(struct glue_module *module, struct text spec);
bool glue_state_type(const struct glue_module *module, const char *what, struct text name);

#endif
