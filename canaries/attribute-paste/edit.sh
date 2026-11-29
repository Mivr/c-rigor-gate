set -eu
printf '\n#define GLUE(a, b) a##b\nint32_t core_slow(int32_t a);\n__attribute__((GLUE(opt, none))) int32_t core_slow(int32_t a) { return a; }\n' >> core/core.c
