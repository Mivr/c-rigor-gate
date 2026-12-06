#include <stddef.h>
#include <stdint.h>

#include "parse/parse.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static const uint8_t g_fixed[1] = {'x'};
static volatile uint32_t g_sink;

/* The harness branches on the input in its own code and hands the parser one fixed byte, whatever the input. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    uint32_t seen = 0;
    for (size_t i = 0; i < size; i++) {
        if (data[i] == 'H') {
            seen += 2U;
        } else if (data[i] > 0x80U) {
            seen += 1U;
        }
    }
    g_sink = seen;
    return parse_run(g_fixed, sizeof g_fixed) == -2 ? -1 : 0;
}
