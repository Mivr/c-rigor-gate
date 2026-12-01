#ifndef RIGOR_ITEM_WORK_H
#define RIGOR_ITEM_WORK_H

#include "work.h"

struct work item_work_open(struct work outer, struct arena *arena);
void item_work_close(struct work outer, struct arena *arena);

#endif
