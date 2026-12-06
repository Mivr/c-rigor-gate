#ifndef RIGOR_GLUE_WIRING_H
#define RIGOR_GLUE_WIRING_H

#include "glue_model.h"

bool glue_wiring_slot(struct glue_module *module, struct text spec);
bool glue_wiring_handle(struct glue_module *module, struct text spec);
bool glue_wiring_use(const struct glue_module *module, struct text name, struct glue_use *use);
bool glue_wiring_entry_use(const struct glue_module *module, struct text name, struct glue_use *use);

#endif
