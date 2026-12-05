#include <stdint.h>

struct packet {
    uint32_t count;
    uint8_t tail[1];
};

static struct packet packets[2];

static uint8_t read_tail(const struct packet *packet, int index) { return packet->tail[index]; }

int main(int argc, char **argv) {
    (void)argv;
    return read_tail(&packets[0], argc + 1);
}
