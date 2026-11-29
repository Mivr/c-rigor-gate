#include "hdr.h"
int32_t hdr_parse(const uint8_t *buf, size_t len) { return len > 0 ? (int32_t)buf[0] : -1; }
