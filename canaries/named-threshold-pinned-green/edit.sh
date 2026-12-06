set -eu
# The control of named-threshold-unpinned: the same limit, and a test that pins its value.
sed -i 's/^int32_t core_sign(int32_t value);$/&\nint32_t core_limit(void);/' core/core.h
printf '\nenum { CORE_LIMIT = 100 };\n\nint32_t core_limit(void) {\n    return CORE_LIMIT;\n}\n' >> core/core.c
sed -i 's|^CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign })$|static void t_limit(ctest_t *t) {\n    CHECK_EQ_I64(t, core_limit(), 100);\n}\n\nCTEST_SUITE("core", { "add", t_add }, { "limit", t_limit }, { "sign", t_sign })|' core/core_test.c
grep -q 'int32_t core_limit(void);' core/core.h
grep -q '{ "limit", t_limit }' core/core_test.c
