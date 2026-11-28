set -eu
printf '\nint count_tags(const int *p, int n);\nint count_tags(const int *p, int n) {\n    int c = 0;\n    for (int i = 0; i < n; i++) {\n        if (p[i] > 0) {\n            c++;\n        }\n    }\n    return c;\n}\n' >> util/util.c
