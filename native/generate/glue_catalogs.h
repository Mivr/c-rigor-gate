#ifndef RIGOR_GLUE_CATALOGS_H
#define RIGOR_GLUE_CATALOGS_H

#include "glue_model.h"

bool glue_catalogs_read(struct glue_module *module, const char *path);
const struct glue_entry *glue_catalogs_find(const struct glue_module *module, struct text name);

#endif
