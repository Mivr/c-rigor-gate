set -eu
printf '\nint32_t util_count(int32_t n);\nint32_t util_count(int32_t n) {\n    register int i;\n    int c = 0;\n    for (i = 0; i < n; i++) {\n        c++;\n    }\n    return c;\n}\n' >> util/util.c
