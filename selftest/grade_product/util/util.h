#ifndef UTIL_H
#define UTIL_H

#include <stdint.h>
#include <stddef.h>

int32_t util_sum(const int32_t *values, size_t count);

/* Returns a malloc'ed array {0, 1, ..., count - 1}; the caller frees it. */
int *util_make_ramp(size_t count);

#endif
