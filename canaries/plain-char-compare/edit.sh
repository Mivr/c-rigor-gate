set -eu
printf '\nint util_is_high(const char *s, int i);\nint util_is_high(const char *s, int i) {\n    return (int)s[i] >= 0x80;\n}\n' >> util/util.c
