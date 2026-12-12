#ifndef PROBE_H
#define PROBE_H

#include <stddef.h>

/* Leaves bytes in a frame, then counts those that a second call at the same depth finds in its uninitialised locals. */
size_t probe_left_behind(void);

#endif
