set -eu
printf '\n#include <stdarg.h>\nint core_test_sum(int n, ...);\nint core_test_sum(int n, ...) {\n    va_list ap = {0};\n    int total = 0;\n    va_start(ap, n);\n    for (int i = 0; i < n; i++) { total += va_arg(ap, int); }\n    va_end(ap);\n    return total;\n}\n' >> core/core_test.c
