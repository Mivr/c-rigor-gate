set -eu
printf '\nstatic int util_next(const int *p) {\n    return *p;\n}\nint32_t util_first(const int *p);\nint32_t util_first(const int *p) {\n    int n = 0;\n    if ((n = util_next(p)) > 0) {\n        return n;\n    }\n    return 0;\n}\n' >> util/util.c
