set -eu
printf '\nint32_t util_is_high(const char *s, int32_t i);\nint32_t util_is_high(const char *s, int32_t i) {\n    return (int)s[i] >= 0x80;\n}\n' >> util/util.c
