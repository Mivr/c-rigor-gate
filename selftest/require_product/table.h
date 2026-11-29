#ifndef TABLE_H
#define TABLE_H

#include <stdint.h>

enum { TABLE_CAP = 4 };

/* The value at `index`; `index` must be below TABLE_CAP (a guard stops the process otherwise). */
int32_t table_get(uint32_t index);

#endif
