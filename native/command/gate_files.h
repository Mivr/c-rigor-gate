#ifndef RIGOR_GATE_FILES_H
#define RIGOR_GATE_FILES_H

#include "signatures.h"

bool gate_files_programs(struct signing signing, const char **directory);
bool gate_files_path(struct signing signing, const char *name, const char **path);
bool gate_files_third_party(struct signing signing, const char **directory);

#endif
