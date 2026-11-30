set -eu
cat >> util/util.c <<'CANARY_EOF'

int32_t util_read(const int *p);
int32_t util_read(const int *p)
{
    return *p + 1;
}
int32_t util_peek(int32_t seed);
int32_t util_peek(int32_t seed)
{
    int local = seed;
    return util_read(&local);
}
CANARY_EOF
grep -q 'util_read(&local)' util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
python3 - <<'CANARY_PY'
path = "util/util_test.c"
text = open(path, encoding="utf-8").read()
suite = 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })'
assert suite in text
text = text.replace(suite, 'int32_t util_read(const int *p);\nint32_t util_peek(int32_t seed);\n\nstatic void t_peek(ctest_t *t)\n{\n    const int nine = 9;\n    CHECK_EQ_I64(t, util_peek(4), 5);\n    CHECK_EQ_I64(t, util_read(&nine), 10);\n}\n\n' + 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "peek", t_peek })')
open(path, "w", encoding="utf-8").write(text)
CANARY_PY
grep -q 't_peek' util/util_test.c
