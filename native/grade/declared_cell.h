#ifndef RIGOR_DECLARED_CELL_H
#define RIGOR_DECLARED_CELL_H

#include "grading.h"
#include "result.h"

bool declared_cell_choose(struct grading *grading, const struct git *git);
void declared_cell_note(const struct grading *grading, struct arena *arena, struct gate_result *notes);

#endif
