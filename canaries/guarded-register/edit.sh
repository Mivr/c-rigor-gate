set -eu
printf '\nint util_count(int n);\nint util_count(int n) {\n    register int i = n;\n    int c = 0;\n    for (i = 0; i < n; i++) {\n        c++;\n    }\n    return c;\n}\n' >> util/util.c
