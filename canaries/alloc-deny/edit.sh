set -eu
printf '\nvoid *malloc(uint64_t n);\nvoid free(void *p);\nvoid *core_grab(uint64_t n);\nvoid core_drop(void *p);\nvoid *core_grab(uint64_t n) { return malloc(n); }\nvoid core_drop(void *p) { free(p); }\n' >> core/core.c
grep -q 'malloc(n)' core/core.c
