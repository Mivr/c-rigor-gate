#include <stddef.h>
#include <stdint.h>

#include "selftest/scratch_fuzz/sum/sum.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static volatile uint32_t g_sink;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    g_sink = sum_bytes(data, size);
    return 0;
}
