# Checked conversions: `gate//rt:conv` and `c_enum` (T069, issue #69)

`-Wconversion` makes an implicit narrowing a compile error, but an explicit cast still truncates silently:
`uint16_t n = (uint16_t)len;` drops the high bits of a `size_t`, `(int)d` of a `double` out of range is undefined
behaviour, and `(enum cmd)byte` makes an enum value no enumerator has (NUM-04, NUM-13, UB-05, UB-06; the Ariane 5 501
loss was one such conversion). The structure gate reports every such cast in product text as `unchecked-narrowing-cast`
(docs/structure.md). The product converts through gate-owned code instead:

| To do | Use | Never |
|---|---|---|
| an integer to a narrower integer | `conv_<from>_to_<to>(value, &out)` of `rt/conv.h` | `(uint16_t)len` |
| a `double` to an integer | `conv_double_to_<to>(value, &out)` | `(int32_t)d` |
| an integer to `bool` | `conv_u32_to_bool(value, &out)` (only 0 and 1 are a bool) | `(bool)x` |
| an integer read from input to an enum | the decoder a `c_enum` generates | `(enum cmd)byte` |

An integer constant written in the source that fits its target (`(uint8_t)200`), a widening cast and a cast of an enum to
its own type (clang's cast kind `NoOp`) are no finding, anywhere. A cast from one enum type to another is `to-enum`, as
from an integer: it can make a value no enumerator of the target has (UB-05). A cast of a constant to an enum
(`(enum cmd)0`, `(enum cmd)CMD_PING`) is `to-enum` too: the scanner does not know which values the enum has, and an
enumerator needs no cast.

## `rt/conv.h` (`gate//rt:conv`)

```c
#include "rt/conv.h"            /* BUCK: deps = ["gate//rt:conv"] */

uint16_t wire_len16(size_t len, uint16_t fallback) {
    uint16_t n = fallback;
    if (conv_size_to_u16(len, &n) != CONV_OK) {
        return fallback;
    }
    return n;
}
```

Every helper is `static inline enum conv_status conv_<from>_to_<to>(<from> value, <to> *out)`: it writes `*out` and
returns `CONV_OK` when the value fits the target exactly, and returns `CONV_RANGE` with `*out` unchanged otherwise. A
`double` fits when its truncation toward zero does; a NaN or an infinity never fits. The set: `size_t`, `uint64_t`,
`uint32_t`, `uint16_t` to each narrower unsigned type; `int64_t`, `int32_t` to each narrower signed type; `size_t` to
`int`, `int64_t` to `uint32_t`, `int` to `uint8_t` and `uint16_t`; `double` to `int32_t`, `int64_t`, `uint32_t`,
`uint64_t`; `uint32_t` to `bool`. A missing pair is a change to the gate (one more hand-written function), not a cast
in the product.

The library is header-only and gate-owned, like `gate//rt:require` (docs/require.md). A `c_library`, `c_binary` or
`c_test` may list it in `deps` (a library also in `exported_deps`); no other macro may. The gates treat it as they treat
`rt:require` (`facts_rt.LABELS`): `buckfiles` accepts exactly the label, `symbols`, `layering` and `structure` need no
facts or policy entry for it, and the `unmutated-function` check skips its functions (a header of another cell). The
trap allowance of `rt/require.h` is not extended to it.

**Which label is the gate's (#317).** The scanners write a target's label as `gate//rt:conv` only when it is in the cell
the gate's rule resolved its own targets to (`cscan.bind_label`, `cscan.GATE_TARGETS`, `--gate-cell` from the rule's own
`gate//rt:require` attribute): `gate` in a product grade, `root` when the gate is the root cell. `facts_rt.is_runtime` is
an exact match on that label. A product package spelled `//rt:conv` in a product grade keeps its spelling and is a
product module: `structure` grades it (its casts are findings, a dep on it needs its facts) and `semantic-suppressions`,
`symbols`, `layering` and `guards` judge it (`facts_third_party.split` keeps it).

**Why its casts are not the product's.** The structure scanner (`structure_scan.py`, `--gate-marker`) drops a cast
whose file the compiler read from the gate's own tree: a cell other than the product's, or, when the gate is the root
cell (its own selftests), the header tree `/<cell>/rt/__conv__/` (and those of `rt:require` and `ctest`). It is the
computed fact the semantic scanner already uses for `rt/require.h` (T131), from the same one walk (#317:
`cscan.is_gate_path` under the action's real output root `buck-out/<version>`, `cscan.OutputRoot`, read from the
action's own `--out`; the structure scanner loads `cscan.py` with `--cscan` and has no copy of it). It is never a name
the product or its policy declares, so there is nothing to exempt: a product's own file called `rt/conv.h`, or a
product path that copies the marker deeper down, is the product's text and its casts are findings. A product path with
a `buck-out` segment anywhere (`core/buck-out/v2/gen/gate/...`) never enters the tree (`product_layout.ALWAYS_EXCLUDED`,
`buckfiles`: `ignored-code`), and the scanner would read it as the product's anyway: only the real output root counts.
The helpers' functions are still reported to the structure gate like any header function (limits, names, side effects).

**A product macro cannot rewrite the helpers.** The casts in `rt/conv.h` are the gate's only while its text means what it
says. A product `#define uint16_t uint8_t` written before the include would make `conv_size_to_u16` check against
`UINT16_MAX` and then truncate to 8 bits, with no cast in product text. The semantic gate already refuses a product
`#define` of a keyword, a reserved name or a macro the toolchain defines (`UINT16_MAX`, `INT_MAX`, `bool`). The header
refuses every other name its helpers use (the fixed-width types and `size_t`, `value`, `out`, `conv_status`, `CONV_OK`,
`CONV_RANGE`) with an `#error` when one of them is a macro, so such a product does not build.

## `c_enum`: an enum and its switch-based decoder

```
c_enum(name = "cmd", symbol = "cmd", values = {"CMD_PING": 1, "CMD_PONG": 2, "CMD_RESET": 7}, visibility = ["PUBLIC"])
```

A `c_library` `name` with the header `<package>/<name>.h`:

```c
enum cmd { CMD_PING = 1, CMD_PONG = 2, CMD_RESET = 7, };
bool cmd_decode(uint32_t raw, enum cmd *out);
```

and one generated `.c` whose `cmd_decode` is a single `switch (raw)`: one `case` per value writes the enumerator and
returns `true`, the `default` returns `false` and leaves `*out` unchanged. The generated code has no cast. A caller
passes the byte or word it read (`cmd_decode(byte, &c)`; a narrower unsigned type widens implicitly) and checks the
result. The header's include guard is `C_ENUM_<SYMBOL>_<hash>_H`, `<hash>` the first 16 hex digits of the SHA-256 of
its include path (`<package>/<name>.h`, letter case kept): two `c_enum` targets have two include paths and so two guards,
also when their symbols differ only in case (`cmd`, `Cmd`).

`symbol`: a C identifier of at most 24 characters, not a keyword, the enum's tag and the decoder's prefix;
`<symbol>_decode` must not be a reserved name (`str`, `mem`, `is`, `to` and a lowercase letter, `E` and a digit or a
capital: C17 7.31). `values`: a dict literal of enumerator name (a C identifier) to an int literal from 0 to
2147483647; names and values each distinct; at most 4096 of them; the enumerators keep the order written.

Both files are generated at build time by `<name>__gen`, the rule `rules/enum.bzl`, which runs
`gate/rigor_lib/enum2c.py` (`python3 -I -B`, stdlib only; the output is a pure function of the arguments), like
`po2c.py` for `c_catalog` and `bin2c.py` for `c_embed`. Nothing generated is checked in. Every bad input is a build
error of that action (`enum2c: error: ...`); a `values` that is not a dict of ints is an analysis error of the macro.
`rigor buckfiles` accepts `c_enum` with literal arguments only (`symbol` a string, `values` a dict of string keys and
int literals, `name`, `visibility`; no `srcs`, `headers`, `deps` or flags).

**How the other gate steps see it.** As a `c_embed` (docs/grade.md): the generated `.c` is compiled with the sealed
warnings and the sanitizers, and `c_facts` scans it (`generated`), so its one export is `<symbol>_decode`. It has no
`srcs`, so no `c_structure` target, and an empty `mutsrc`: its policy entry needs `level = "L1"` and
`exports = ["<symbol>_decode"]`. It is a leaf library for architecture, layering and decoupling.

## Tests and canaries

Unit tests: `gate/tests/test_conv.py` (the label in every gate, the header's shape), `gate/tests/test_enum2c.py` (the
generated text, every refusal, the command line, `rigor buckfiles`), `gate/tests/test_structure_scan_intcasts.py` (a
real clang AST with casting headers in a gate tree, the gate's root tree, a product path that copies the marker, and the
product's own tree), `gate/tests/test_structure_conv_origin.py` (a real clang AST of a product source and header under
`core/buck-out/v2/gen/gate/`, refused at tree assembly and the product's at the scanner; the header tree of a product
package `//rt:conv`; an enum-to-enum cast) and `gate/tests/test_structure_intcasts.py` (the decision). Selftest: case `T069` of
`selftest/structure.sh` (`narrowconv`: a module that converts through `rt/conv.h`, with the gate as the root cell) and
its `IMPOSSIBLE` case `narrowrename` (a product `#define uint16_t uint8_t` before the include does not build).
Canaries: `narrowing-cast-u16` and `narrowing-cast-enum` (red); `rt-conv-buck-out-spoof` (a casting copy of `rt/conv.h`
under `core/buck-out/v2/gen/gate/`: `buckfiles` ignored-code) and `rt-conv-spoof` (a product package `//rt:conv` with a
pragma and an attribute: judged like `rt-require-spoof`) (red); controls `narrowing-cast-green` (an L3 library using
`conv_size_to_u16`, with its witness) and `enum-decoder-green` (a `c_enum` and its test).

## What it does not show

Implicit narrowing is already a compile error under `-Wconversion`. The rule does not judge whether the caller handles
`CONV_RANGE` or a `false` from a decoder well; that is the tests' and the mutants' job. The helpers are tested by
these unit tests and the selftest, not by the product's tests.
