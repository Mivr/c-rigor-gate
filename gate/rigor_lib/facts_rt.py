"""`gate//rt:require` (T128) and `gate//rt:conv` (T069): the gate libraries besides `ctest` and the third-party libraries
a product may name. Both are header-only; what follows holds for both (`is_runtime`), except the trap allowance, which
is `rt/require.h`'s alone.

`rt/require.h` defines `rigor_require(cond)`, a function whose only effect is `__builtin_trap()` when `cond` is false.
A product `c_library`, `c_binary` or `c_test` lists the label in `deps` and includes the header. What the gates do:

* `buckfiles` accepts exactly these labels (any other `gate//` label is refused as before);
* `facts_third_party.split` drops its facts: gate code, nothing is checked on it, and it exports nothing;
* `symbols` does not ask for facts of it (`missing-dep-facts`) and it needs no policy entry;
* the semantic scan accepts the `__builtin_trap` the scanner finds in `rt/require.h` in a unit of a target that
  depends on the label. A `__builtin_trap` anywhere else is judged as before (`allow_builtins`).

Both labels are matched exactly (#317). The scanners write a label of the gate's own target as `gate//rt:require` or
`gate//rt:conv` only when the target is in the cell the gate's rule resolved its own targets to (`cscan.bind_label`,
`cscan.GATE_TARGETS`, `--gate-cell`): `gate` in a product grade, `root` when the gate is the root cell (its selftests). A
product package spelled `//rt:require` or `//rt:conv` in a product grade keeps that spelling and is the product's, judged
like any other module.

The header is told apart by its path as the scanner reports it (`rt/require.h`, Buck's header tree without the
configuration prefix), by the scanner's `gate` flag (the compiler read the file from the gate cell's output tree; a
product's own `rt/require.h` is not) and by the dependency. The name `rigor_require` is reserved in product code
(`reserved-identifier`).
"""

LABEL = "gate//rt:require"
HEADER = "rt/require.h"
TRAP = "__builtin_trap"
NAME = "rigor_require"          # reserved in product code (T131): calling it is the only use
# T069: the checked conversions (`rt/conv.h`, docs/conv.md), the one place a narrowing, float-to-int or int-to-bool cast
# may stand. The structure scanner tells the header's casts apart by where the compiler read it (structure_scan.Files).
CONV_LABEL = "gate//rt:conv"
LABELS = (LABEL, CONV_LABEL)       # every header-only gate runtime library a product may name (cscan.GATE_TARGETS)


def is_require(label):
    """The label is the gate's own `rt:require` (as `cscan.bind_label` wrote it), never a spelling of another cell's."""
    return label == LABEL


def is_runtime(label):
    """One of the header-only gate runtime libraries (`LABELS`, as `cscan.bind_label` wrote them): gate code, exports
    nothing, needs no facts or policy. An exact match, as `is_require`: a product package spelled `//rt:conv` in a product
    grade is the product's, judged like any other module (#317)."""
    return label in LABELS


def depends(facts):
    """True when the target lists the library among its deps (deps of a library include its `exported_deps`)."""
    return any(is_require(dep) for dep in facts.deps)


def is_gate_trap(facts, name, file, gate):
    """The identifier fact (name, file) is the trap inside the gate's header (`gate`: the scanner saw the file
    in the gate cell's output tree, not the product's), in a target that depends on it."""
    return gate and name == TRAP and file == HEADER and depends(facts)


def is_reserved_use(name):
    """An identifier fact that is a product's use of the reserved name other than a call (the scanner reports the
    name itself for a declaration, a definition or an address, and `#define`/`#undef` of it)."""
    return name in (NAME, "#define " + NAME, "#undef " + NAME)
