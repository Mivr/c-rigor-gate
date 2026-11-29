set -eu
printf '\nint32_t util_stack(uint32_t n);\nint32_t util_stack(uint32_t n) {\n    unsigned char *p = __builtin_alloca(n);\n    p[0] = 1;\n    return p[0];\n}\n' >> util/util.c
