set -eu
printf '\nint32_t util_fill(int *a, int32_t j);\nint32_t util_fill(int *a, int32_t j) {\n    int i = 0;\n    a[j] = i++;\n    return i;\n}\n' >> util/util.c
