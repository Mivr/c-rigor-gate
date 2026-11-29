set -eu
printf '\n#include <stdint.h>\nint util_is_high(const uint8_t *s, int i);\nint util_is_high(const uint8_t *s, int i) {\n    return s[i] >= 0x80;\n}\n' >> util/util.c
