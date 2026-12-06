# Scopes: the `scopes` judge (G1)

`scopes` keeps the borders of a product's architecture: every module has one scope, a system holds few subsystems, a
subsystem few modules, and a module stays small. The scope file is gate-owned (beside `product.toml`), so the product cannot
move its own borders; the judge stops new violations, and the ones a product has when it is registered are baselined.

Status: the judge (`native/src/scopes_*.c`) and its test program (`native/scopes_test`) exist. It is not yet a gate of the
grade: `gate/order.txt`, `rules/grade.bxl`, the planner and the input that lists the modules come in a later change.

## The scope file

```toml
[[application]]                # one composition root; a product may have several
name = "shop"
binary = "//app/root:root"         # its c_binary; its host core must be in this target's dependency closure

[[application]]
name = "kiosk"
binary = "//kiosk/root:root"

[caps]                         # optional; each value may only lower the gate's
system_subsystems = 5          # subsystems a system holds
subsystem_modules = 20         # modules a subsystem holds
module_code_lines = 2000       # code lines of a module of a subsystem, a system part or a library
driver_code_lines = 1000       # code lines of a driver package
host_core_code_lines = 2500    # code lines of one application's host core, all its packages together
system_part_modules = 5        # modules a system part holds

[[library]]                    # stateless code that modules call directly
name = "lib.base"
paths = ["lib/base/**"]

[[driver]]                     # the only code that does I/O; each package is one driver
name = "lib.io"
paths = ["lib/io/**"]

[[host_core]]                  # sequencer, logs, selectors, wiring, the composition root
name = "shop.core"
application = "shop"           # may be left out when the file has one application
paths = ["lib/rt/**", "app/root"]

[[host_core]]
name = "kiosk.core"
application = "kiosk"
paths = ["kiosk/root"]

[[system]]                     # groups subsystems; holds no module itself
name = "store"
paths = ["app/store/**"]

[[subsystem]]
name = "store.cart"
system = "store"
paths = ["app/store/cart/**"]

[[system_part]]                # system/, foreign/ or shared/ directly under the system: not a subsystem
name = "store.shared"
system = "store"
paths = ["app/store/shared/**"]

[[generic_module]]             # a pure module no system owns; systems and applications instance it
name = "mod.http"
paths = ["lib/mod/http/**"]
catalog = "lib/mod/http/catalog"   # its one package that other generic modules may use

[kinds]                        # optional; the module kinds of symbols (#483), docs/product-checks.md
data = ["app/store/system"]    # layouts and constant tables: stateless, reached by anyone
host_only = ["lib/rt/evhost"]  # libraries only the host core and drivers may reach
sim_only = ["lib/sim/**"]      # simulation: only tests, fixtures and other sim_only packages may reach it
```

- A **module** is one Buck package of the product. Its targets share its scope. Targets of kind `c_test` and `c_fuzz` are not
  counted, and a package that has only those needs no scope.
- `paths` are globs over package paths (`*` within a segment, `**` across segments). A pattern matches a package if it matches
  the package's path or the path of its build file, so `lib/base/**` takes the package `lib/base` and every package below it,
  and `app/root` takes exactly that package.
- Every module must match exactly one `library`, `driver`, `host_core`, `subsystem`, `system_part` or `generic_module`
  table. A **generic module** belongs to no system: each of its packages is a module under `module_code_lines`, and
  `catalog` names its one catalog package, which must lie inside its paths (#483). What it may reach is `symbols`'s
  (docs/product-checks.md, "Module kinds").
- `[kinds]` changes no count of `scopes`: it gives some packages another kind for `symbols`, which checks its patterns
  against the packages (one that matches none, `data` on a driver or the host core, `host_only` on anything but a
  library, or a package in two lists is an internal error there). `scopes` reads the table, and refuses an unknown key. A `system` only
  groups subsystems and system parts: each names its system, and its packages must lie inside the system's paths.
- A **system part** is a package of a system that is not a subsystem: the system's declaration, its catalog of foreign
  events, code its subsystems share. It has exactly one path, `<root>/system`, `<root>/foreign` or `<root>/shared` (or the
  same with `/**`), where `<root>` is one of its system's paths without a trailing `/**`; a system has at most one part of
  each of the three. It does not count toward `system_subsystems`, holds at most `system_part_modules` modules, and each
  of its packages is a module under `module_code_lines`.
- An **application** is one composition root. A file holds one `[application]` table or several `[[application]]`
  tables, with unique names. Each names its `c_binary` target (`binary = "//package:name"`): the target must be in the
  module list with kind `c_binary`, and every package of the application's host core must hold a target in that binary's
  dependency closure (the `deps` of the module list, followed transitively). Two applications never name one binary,
  and no application's binary reaches a package of another application's host core. Each `host_core` table names its
  application (`application = "..."`); with one application the key may be left out. Each application's host core is
  capped on its own: the applications do not add up.
- Names are unique within a kind. Unknown keys, a cap above the gate's, a subsystem or system part naming an unknown system
  or none, a package matched by two tables, a package of a subsystem or system part outside its system, two applications
  with one name, an application without a `binary` label or whose binary is no `c_binary` of the list, two applications
  with one binary, a host-core package outside its binary's closure or inside another application's binary's closure, a
  `host_core` table naming an unknown application (or none, when there are several), a system part off the three
  directories or a second one of a directory, and a generic module without a `catalog` or with one outside its paths
  are defects of the gate's file: the judge stops with an internal error (exit 2), since the product cannot fix them.
- The caps are the gate's, from the size proposal of the first trial on a product: a driver at most 1,000 code lines, an
  application's host core at most 2,500 over all its `host_core` tables together, every other module 2,000, and at most 5 modules in a
  system part (#501). They are open to the owner (gate-events open question 5); a scope file may only lower them.

## Its input: the modules

The judge reads the modules as JSON, schema `scopes-modules/1`:

```json
{"schema": "scopes-modules/1",
 "targets": [{"label": "//app/store/cart/basket:basket", "kind": "c_library", "deps": ["//lib/base:base"],
              "files": [{"path": "app/store/cart/basket/basket.c", "code_lines": 1500}]}]}
```

A module's size is the sum of `code_lines` over the distinct files of its counted targets (a header two targets list counts
once). How code lines are counted is the producer's (a line that holds code, not blank and not only a comment); the producer is
part of the wiring.
A file's `code_lines` is a whole number from 0 to 10,000,000; a larger one is an internal error, so a sum cannot wrap.
`deps` (optional, a list of labels; none when left out) are the target's direct `deps` and `exported_deps`. The judge
follows them from each application's binary; a label that is not in the list (a gate or third-party library) is not followed.

## Findings

| Rule | Severity | When | Keys |
|---|---|---|---|
| `target-without-scope` | error | a counted target whose package matches no table | `target`, `package` |
| `system-too-many-subsystems` | error | a system with more subsystems than `system_subsystems` | `scope`, `subsystems`, `cap` |
| `subsystem-too-many-modules` | error | a subsystem with more modules than `subsystem_modules` | `scope`, `modules`, `cap` |
| `system-part-too-many-modules` | error | a system part with more modules than `system_part_modules` | `scope`, `scope_kind`, `modules`, `cap` |
| `module-too-large` | error | a module of a library, subsystem or system part above `module_code_lines`, a driver package above `driver_code_lines`, or an application's host core (`scope` = the application's name, `scope_kind` = `application`) above `host_core_code_lines` | `scope`, `scope_kind`, `target` (not for the host core), `code_lines`, `cap` |
| `no-scopes` | info | the product has no scope file; nothing else is checked | - |

Every error finding names its scope or target, so a baseline row can hold it; the rows come with the shrink-only baselines (E0).
Metadata: `applications` (the names, in the file's order), `modules`, `unscoped`, `scopes`.

## Tests

`native/scopes_test` runs every case directory of `native/scopes_test/cases` (`scopes.toml`, `modules.json`,
`expected.json`) through the judge and compares the result bytes: one case per finding, the product without a file, the two
host core tables counted together, two applications capped apart (and one over its cap), system parts that do not count
as subsystems (one over the module cap, one over `system_part_modules`), and the defects of the file (two scopes, a raised
cap, a package outside its system, an unknown key, two tables of one kind with one name, a subsystem of an unknown system,
a file above 10,000,000 code lines, two applications with one name, `application` on a library, a host core of an unknown
application or of none among several, a system part of an unknown system, of none, off the three directories, with two
paths, or a second one of a directory; two applications with one binary, a binary that reaches another application's host
core, an application without a binary, with a binary that is no label, unknown, or a library, or whose host core is
outside the binary's closure; `deps` that are not a list).
`native/tools/cc_build.sh` builds the same program as `scopes_cases`, and `native/tools/test.sh` runs it, so CI runs it too.

```
buck2 build //native/scopes_test:scopes_test --show-output
<path of scopes_test> native/scopes_test/cases
```
