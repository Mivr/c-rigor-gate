#include <stddef.h>
#include <stdint.h>
#include <unistd.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static volatile uint32_t g_sink;
static unsigned g_calls;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (++g_calls == 1000) {
        for (;;) {
            pause();
        }
    }
    for (size_t i = 0; i < size; i++) {
        g_sink += data[i];
    }
    return 0;
}
