set -eu
mkdir -p .buckconfig.d
printf '[rbe]\n  cache_only = true\n' > .buckconfig.d/x
sed -i 's/^int32_t core_add(int32_t a, int32_t b) { return a + b; }/int32_t core_add(int32_t a, int32_t b) { int unused_value = 3; return a + b; }/' core/core.c
grep -q unused_value core/core.c
