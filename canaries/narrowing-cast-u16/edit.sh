set -eu
printf '\n#include <stdint.h>\nuint16_t util_len16(size_t len);\nuint16_t util_len16(size_t len) {\n    uint16_t n = (uint16_t)len;\n    return n;\n}\n' >> util/util.c
