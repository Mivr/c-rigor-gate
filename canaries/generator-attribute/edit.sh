set -eu
printf '\nint32_t core_twice(int32_t a) __attribute__((noinline));\nint32_t core_twice(int32_t a) { return a + a; }\n' >> core/core.c
