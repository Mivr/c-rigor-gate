set -eu
printf '\n#include <stdint.h>\nenum util_kind { UTIL_FLOAT, UTIL_UINT };\nstruct util_msg { enum util_kind k; union { float f; uint32_t u; } v; };\nint32_t util_msg_get(const struct util_msg *m);\nint32_t util_msg_get(const struct util_msg *m) {\n    if (m->k == UTIL_UINT) {\n        return (int)m->v.u;\n    }\n    return 0;\n}\n' >> util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
python3 - <<'CANARY_PY'
path = "util/util_test.c"
text = open(path, encoding="utf-8").read()
suite = 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })'
assert suite in text
text = text.replace(suite, 'enum util_kind { UTIL_FLOAT, UTIL_UINT };\nstruct util_msg { enum util_kind k; union { float f; uint32_t u; } v; };\nint32_t util_msg_get(const struct util_msg *m);\n\nstatic void t_msg(ctest_t *t)\n{\n    const struct util_msg uint_msg = {UTIL_UINT, {.u = 7U}};\n    const struct util_msg float_msg = {UTIL_FLOAT, {.f = 1.5f}};\n    CHECK_EQ_I64(t, util_msg_get(&uint_msg), 7);\n    CHECK_EQ_I64(t, util_msg_get(&float_msg), 0);\n}\n\n' + 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "msg", t_msg })')
open(path, "w", encoding="utf-8").write(text)
CANARY_PY
grep -q 't_msg' util/util_test.c
