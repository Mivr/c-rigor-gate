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
