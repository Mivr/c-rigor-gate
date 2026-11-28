set -eu
printf '\nstatic const int _Count = 3;\nint util_count(void);\nint util_count(void) {\n    return _Count;\n}\n' >> util/util.c
