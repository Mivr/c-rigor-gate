set -eu
# One byte through a pointer, no length: this canary is about plain char, not fuzzing (#34: an export that takes a byte
# buffer followed by an integer is a parser by its facts and must be fuzzed).
printf '\n#include <stdint.h>\nint32_t util_is_high(const uint8_t *s);\nint32_t util_is_high(const uint8_t *s) {\n    return s[0] >= 0x80;\n}\n' >> util/util.c
