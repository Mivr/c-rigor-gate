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
    if (size >= 5 && data[0] == 'F' && data[1] == 'L' && data[2] == 'E' && data[3] == 'X') {
        seen += packets[0].tail[data[4] & 3U];
    }
    return 0;
}
