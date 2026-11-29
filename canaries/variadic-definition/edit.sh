set -eu
printf '\n#include <stdarg.h>\nint32_t util_log_f(const char *fmt, ...);\nint32_t util_log_f(const char *fmt, ...) {\n    va_list ap;\n    va_start(ap, fmt);\n    int c = va_arg(ap, int);\n    va_end(ap);\n    return (unsigned char)fmt[0] + c;\n}\n' >> util/util.c
