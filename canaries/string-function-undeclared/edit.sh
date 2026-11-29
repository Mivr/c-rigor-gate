set -eu
printf '\nchar *strchr(const char *s, int c);\nchar *core_find(const char *s, int c);\nchar *core_find(const char *s, int c) { return strchr(s, c); }\n' >> core/core.c
grep -q 'strchr(s, c)' core/core.c
