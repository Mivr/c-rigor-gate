#ifndef HDR_H
#define HDR_H
#include <stddef.h>
#include <stdint.h>

int32_t hdr_parse(const uint8_t *buf, size_t len);
#endif
