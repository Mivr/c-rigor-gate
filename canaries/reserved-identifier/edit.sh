set -eu
printf '\nstatic const int32_t _Count = 3;\nint32_t util_count(void);\nint32_t util_count(void) {\n    return _Count;\n}\n' >> util/util.c
