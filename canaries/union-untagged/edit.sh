set -eu
printf '\n#include <stdint.h>\nunion util_bits { float f; uint32_t u; };\nint32_t util_bits_set(union util_bits *b);\nint32_t util_bits_set(union util_bits *b) {\n    b->f = 1.0f;\n    return (int)b->u;\n}\n' >> util/util.c
