#ifndef FZ_TICK_H
#define FZ_TICK_H

#include <stdint.h>

/* A counter whose second call takes another branch than its first, whatever the input: product code that a batch of runs
   in one process reaches by repetition alone. */
uint32_t tick_next(void);

#endif
