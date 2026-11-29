set -eu
printf '\nint strcmp(const char *a, const char *b);\nint core_cmp(const char *a, const char *b);\nint core_cmp(const char *a, const char *b) { return strcmp(a, b); }\n' >> core/core.c
grep -q 'strcmp(a, b)' core/core.c
