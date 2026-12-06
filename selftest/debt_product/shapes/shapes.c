#include "shapes/shapes.h"
#include "shapes/banner.h"
#include "other/text.h"

int32_t shapes_total(int32_t first, int32_t second) {
    int32_t total = 0;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    total += first;
    return total + second;
}

int32_t shapes_apply(shapes_step_t step, int32_t value) {
    return step(value);
}

int32_t shapes_any(int32_t (*any)(int32_t first, ...)) {
    return any(4, 5);
}

size_t shapes_banner_size(void) {
    return shapes_banner_of_the_shapes_lib_len;
}

size_t shapes_text_size(void) {
    return other_text_len;
}

uint8_t shapes_low(int32_t value) {
    return (uint8_t)value;
}
