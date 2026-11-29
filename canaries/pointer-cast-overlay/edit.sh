set -eu
printf '\n#include <stdint.h>\nstruct hdr { uint8_t kind; uint8_t len; };\nint32_t util_hdr_kind(const uint8_t *buf);\nint32_t util_hdr_kind(const uint8_t *buf) {\n    const struct hdr *h = (const struct hdr *)buf;\n    return h->kind;\n}\n' >> util/util.c
