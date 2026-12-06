#ifndef SHAPES_H
#define SHAPES_H

#include <stddef.h>
#include <stdint.h>

typedef int32_t (*shapes_step_t)(int32_t value);

int32_t shapes_total(int32_t first, int32_t second);
int32_t shapes_apply(shapes_step_t step, int32_t value);
int32_t shapes_any(int32_t (*any)(int32_t first, ...));
size_t shapes_banner_size(void);
size_t shapes_text_size(void);
uint8_t shapes_low(int32_t value);

#endif
