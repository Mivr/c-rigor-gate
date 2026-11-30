set -eu
printf '\nstatic int util_next(const int *p) {\n    return *p;\n}\nint32_t util_first(const int *p);\nint32_t util_first(const int *p) {\n    int n = util_next(p);\n    if (n > 0) {\n        n++;\n    }\n    return n;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
python3 - <<'CANARY_PY'
path = "util/util_test.c"
text = open(path, encoding="utf-8").read()
suite = 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })'
assert suite in text
text = text.replace(suite, 'int32_t util_first(const int *p);\n\nstatic void t_first(ctest_t *t)\n{\n    const int five[1] = {5};\n    const int one[1] = {1};\n    const int zero[1] = {0};\n    const int minus[1] = {-3};\n    CHECK_EQ_I64(t, util_first(five), 6);\n    CHECK_EQ_I64(t, util_first(one), 2);\n    CHECK_EQ_I64(t, util_first(zero), 0);\n    CHECK_EQ_I64(t, util_first(minus), -3);\n}\n\n' + 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "first", t_first })')
open(path, "w", encoding="utf-8").write(text)
CANARY_PY
grep -q 't_first' util/util_test.c
