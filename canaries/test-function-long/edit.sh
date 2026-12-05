set -eu
# t_long: a test function of 44 lines and 42 statements in //core:core_test, over the test limits of 30 and 30 (#262).
{ printf '\nstatic void t_long(ctest_t *t) {\n    int64_t total = 0;\n'
  for i in $(seq 1 40); do printf '    total += %d;\n' "$i"; done
  printf '    CHECK_EQ_I64(t, total, 820);\n}\n\n'; } > core/long_part.txt
sed -i '/^CTEST_SUITE/d' core/core_test.c
cat core/long_part.txt >> core/core_test.c
rm core/long_part.txt
printf '%s\n' 'CTEST_SUITE("core", { "add", t_add }, { "sign", t_sign }, { "long", t_long })' >> core/core_test.c
