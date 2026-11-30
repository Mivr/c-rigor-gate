set -eu
# #317 control: the real gate//rt:require, named by a product library that guards with it. The binding of gate labels
# to the gate's cell and of gate files to the real output root must keep this green: its trap is the gate's.
python3 - <<'PY'
def edit(path, old, new):
    text = open(path, encoding="utf-8").read()
    assert old in text, (path, old)
    open(path, "w", encoding="utf-8").write(text.replace(old, new, 1))

edit("util/BUCK", 'deps = ["//core:core"],', 'deps = ["//core:core", "gate//rt:require"],')
edit("util/util.c", '#include "core/core.h"\n', '#include "core/core.h"\n#include "rt/require.h"\n')
edit("util/util.c", "    int total = 0;\n", "    rigor_require(count < 65536u);\n    int total = 0;\n")
PY
grep -q 'rigor_require(count' util/util.c
# #31: util is mutated like every library, so its new code has a test of its own.
python3 - <<'CANARY_PY'
path = "util/util_test.c"
text = open(path, encoding="utf-8").read()
suite = 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp })'
assert suite in text
text = text.replace(suite, 'static const int big[65536];\n\nstatic void t_guard(ctest_t *t)\n{\n    CHECK_EQ_I64(t, util_sum(big, 65535U), 0);\n    CHECK_TRAPS(t, util_sum(big, 65536U));\n}\n\n' + 'CTEST_SUITE("util", { "sum", t_sum }, { "ramp", t_ramp }, { "guard", t_guard })')
open(path, "w", encoding="utf-8").write(text)
CANARY_PY
grep -q 't_guard' util/util_test.c
