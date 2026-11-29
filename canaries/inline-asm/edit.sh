set -eu
printf '\n#define ASSEMBLE __asm__\nint32_t util_nop(void);\nint32_t util_nop(void) {\n    ASSEMBLE volatile("" ::: "memory");\n    return 0;\n}\n' >> util/util.c
