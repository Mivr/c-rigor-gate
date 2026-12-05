#include <stddef.h>
#include <stdint.h>

struct packet {
    uint32_t count;
    uint8_t tail[1];
};

static struct packet packets[2];
static uint32_t seen;

int32_t LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int32_t LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size >= 2 && data[0] == 'F') {
        seen += packets[0].tail[size & 1U];
    }
    return 0;
}
