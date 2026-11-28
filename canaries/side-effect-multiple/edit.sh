set -eu
printf '\nint util_fill(int *a, int j);\nint util_fill(int *a, int j) {\n    int i = 0;\n    a[j] = i++;\n    return i;\n}\n' >> util/util.c
