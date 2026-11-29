set -eu
printf '\nstatic int util_next(const int *p) {\n    return *p;\n}\nint32_t util_first(const int *p);\nint32_t util_first(const int *p) {\n    int n = util_next(p);\n    if (n > 0) {\n        n++;\n    }\n    return n;\n}\n' >> util/util.c
