#ifndef FZ_SUM_H
#define FZ_SUM_H

#include <stddef.h>
#include <stdint.h>

/* The sum of the bytes: the product code of the clean and the slow targets, so that a unit reaches code an empty input does not. */
uint32_t sum_bytes(const uint8_t *data, size_t size);

#endif
