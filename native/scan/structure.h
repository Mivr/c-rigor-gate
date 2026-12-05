#ifndef RIGOR_SCAN_STRUCTURE_H
#define RIGOR_SCAN_STRUCTURE_H

#include "arguments.h"
#include "unit_files.h"

bool structure_unit(struct work work, int argument_count, char **arguments);
bool structure_combine(struct work work, int argument_count, char **arguments);
bool structure_files_open(struct unit_files *files, struct work work, const struct file_request *request);

#endif
