#ifndef RIGOR_STANDARD_FILES_H
#define RIGOR_STANDARD_FILES_H

#include "arena.h"
#include "failure.h"

#include <stdbool.h>

bool standard_files_open_missing(struct arena *arena, struct failure *failure);

#endif
