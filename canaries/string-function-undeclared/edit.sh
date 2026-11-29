set -eu
printf '\nint strcoll(const char *a, const char *b);\nint core_coll(const char *a, const char *b);\nint core_coll(const char *a, const char *b) { return strcoll(a, b); }\n' >> core/core.c
grep -q 'strcoll(a, b)' core/core.c
