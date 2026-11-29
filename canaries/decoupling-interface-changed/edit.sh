set -eu
sed -i 's|^int32_t core_add(int32_t a, int32_t b);$|int32_t core_add(int32_t left, int32_t b);|' core/core.h
grep -q '^int32_t core_add(int32_t left, int32_t b);$' core/core.h
