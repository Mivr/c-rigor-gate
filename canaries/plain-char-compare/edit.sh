set -eu
# One byte through a pointer, no length: this canary is about plain char, not fuzzing (#34: an export that takes a byte
# buffer followed by an integer is a parser by its facts and must be fuzzed).
printf '\nint32_t util_is_high(const char *s);\nint32_t util_is_high(const char *s) {\n    return (int)s[0] >= 0x80;\n}\n' >> util/util.c
