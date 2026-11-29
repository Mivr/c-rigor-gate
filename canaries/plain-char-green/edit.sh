set -eu
printf '\n#include <stdint.h>\nint32_t util_is_high(const uint8_t *s, int32_t i);\nint32_t util_is_high(const uint8_t *s, int32_t i) {\n    return s[i] >= 0x80;\n}\n' >> util/util.c
