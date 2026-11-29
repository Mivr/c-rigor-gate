/* A struct overlay of input bytes: a byte pointer cast to a pointer to a struct (INP-14). One pointer-cast finding. */
#include <stdint.h>

struct hdr {
    uint8_t kind;
    uint8_t len;
};

int32_t hdr_kind(const uint8_t *buf)
{
    const struct hdr *h = (const struct hdr *)buf;
    return h->kind;
}
