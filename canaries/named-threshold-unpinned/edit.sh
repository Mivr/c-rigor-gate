set -eu
# A one-value enum names the limit that core_limit returns. The test pins only that the limit is positive, so a mutant
# of the value where it is defined (100 -> 101, 100 -> 99) passes it.
sed -i 's/^int32_t core_sign(int32_t value);$/&\nint32_t core_limit(void);/' core/core.h
printf '\nenum { CORE_LIMIT = 100 };\n\nint32_t core_limit(void) {\n    return CORE_LIMIT;\n}\n' >> core/core.c
sed -i 's|^CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })$|static void t_limit(ctest_t *t) {\n    CHECK(t, core_limit() > 0);\n}\n\nCTEST_SUITE("core", { "add", t_add }, { "limit", t_limit }, { "sign", t_sign })|' core/core_test.c
grep -q 'int32_t core_limit(void);' core/core.h
grep -q '{ "limit", t_limit }' core/core_test.c
