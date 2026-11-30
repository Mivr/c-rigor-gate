set -eu
printf '\nint32_t count_tags(const int *p, int32_t n);\nint32_t count_tags(const int *p, int32_t n) {\n    int c = 0;\n    for (int i = 0; i < n; i++) {\n        if (p[i] > 0) {\n            c++;\n        }\n    }\n    return c;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
python3 - <<'CANARY_PY'
path = "util/util_test.c"
text = open(path, encoding="utf-8").read()
suite = 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })'
assert suite in text
text = text.replace(suite, 'int32_t count_tags(const int *p, int32_t n);\n\nstatic void t_tags(ctest_t *t)\n{\n    const int values[5] = {1, 0, 3, 4, 7};\n    CHECK_EQ_I64(t, count_tags(values, 4), 3);\n    CHECK_EQ_I64(t, count_tags(values, 0), 0);\n}\n\n' + 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "tags", t_tags })')
open(path, "w", encoding="utf-8").write(text)
CANARY_PY
grep -q 't_tags' util/util_test.c
