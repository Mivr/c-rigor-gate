set -eu
printf '\nstruct util_slot_t {\n    int32_t value;\n} __attribute__((aligned(16)));\nint32_t util_slot(int32_t v);\nint32_t util_slot(int32_t v) {\n    struct util_slot_t s = {v};\n    return s.value;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
python3 - <<'CANARY_PY'
path = "util/util_test.c"
text = open(path, encoding="utf-8").read()
suite = 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })'
assert suite in text
text = text.replace(suite, 'int32_t util_slot(int32_t v);\n\nstatic void t_slot(ctest_t *t)\n{\n    CHECK_EQ_I64(t, util_slot(7), 7);\n    CHECK_EQ_I64(t, util_slot(-3), -3);\n}\n\n' + 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "slot", t_slot })')
open(path, "w", encoding="utf-8").write(text)
CANARY_PY
grep -q 't_slot' util/util_test.c
