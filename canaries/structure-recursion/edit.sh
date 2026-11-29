set -eu
printf '\nint32_t util_fact(int32_t n);\nint32_t util_fact(int32_t n) { return n <= 1 ? 1 : n * util_fact(n - 1); }\n' >> util/util.c
