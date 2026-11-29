set -eu
printf '\nint strcmp(const char *a, const char *b);\nint core_cmp(const char *a, const char *b);\nint core_cmp(const char *a, const char *b) { return strcmp(a, b) + 1; }\n' >> core/core.c
grep -q 'strcmp(a, b) + 1' core/core.c
