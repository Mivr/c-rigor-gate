# Event wiring: the scanner `wiring_scan` (G5c, #648)

The judge `events` (G5, [events.md](events.md)) reads the wiring of an application as a JSON document: its systems, their
subsystems, instances, binds, inputs, outlets and routes, and the tables of each module the instances run. `rigor-scan
wiring_scan` reads that wiring from the product's C declarations, without the compiler, and writes the document and a check
file per unit that lets the compiler confirm every number it read. Anything outside the form below is a finding of the scan,
which the judge reports as `wiring-unreadable`; a declaration is never skipped.

It is not parity work: there is no earlier version to compare with.

## Use
`rigor-scan wiring_scan --in UNIT... --out DOCUMENT [--confirm DIRECTORY]` scans every unit (a preprocessed `.c` file) that
defines part of one application's wiring, together. With `--confirm`, and when the scan has no finding, it writes `K.c` for the
`K`-th unit: the unit followed by one `_Static_assert` per value read. Compiling each confirms the scan.

## The form
The contract types are those of the product's runtime, and each unit that defines a wiring object must spell each of them with
its members in this order (`contract-form` otherwise):

| Type | Members |
|---|---|
| `ev_emit` | `kind`, `most`, `entry` |
| `ev_handler` | `kind`, `least`, `entry`, `handle`, `emits`, `emit_count` |
| `ev_fold` | `kind`, `least`, `entry`, `fold` |
| `ev_read` | `selector`, `bytes` |
| `ev_selector` | `name`, `offset`, `bytes`, `folds`, `fold_count` |
| `ev_module` | `name`, `handlers`, `handler_count`, `reads`, `read_count`, `selectors`, `selector_count`, `slots`, `slot_count`, `state_bytes`, `scratch_bytes` |
| `ev_bind` | `slot`, `kind` |
| `ev_instance` | `module`, `state`, `initial`, `state_bytes`, `binds`, `bind_count` |
| `ev_subsystem` | `name`, `catalog`, `instances`, `instance_count` |
| `ev_kind_ref` | `kind`, `entry` |
| `ev_system` | `name`, `subsystems`, `subsystem_count`, `foreign`, `shared`, `shared_count`, `inputs`, `input_count`, `outlets`, `outlet_count`, `step_bytes`, `inbox_bytes`, `inbox_inputs` |
| `ev_route` | `from`, `from_kind`, `into`, `into_kind`, `entry`, `backfill` |
| `ev_application` | `name`, `systems`, `system_count`, `routes`, `route_count` |

What the scanner reads:

- **Objects**: at file scope, `[static] const ev_application NAME = {...};`, `[static] const ev_system NAME = {...};`,
  `[static] const ev_module NAME = {...};`, the row arrays `[static] const T NAME[] = {...};` of the other types, and the list
  `[static] const ev_system *const NAME[] = {...};`. Any other file-scope definition with an initializer of one of these types,
  such as a compound literal or a list of modules, is `declaration-form`, and so is a definition of one of these objects
  with an initializer inside a function.
- **Applications**: no application may be invisible. Every use of the word `ev_application` must be one of: the type of an
  application object read as above; the contract's own `typedef struct ev_application {...} ev_application;` (or
  `typedef struct ev_application ev_application;`); `extern const ev_application NAME;`; or a pointer to const,
  `const ev_application *[const] NAME`, as a named parameter or a struct member. Anything else is `declaration-form`: a
  non-const or block-scope object, one without an initializer, a `struct ev_application` object, a typedef of it, a cast, a
  compound literal, `sizeof`, a function that returns a pointer to one, a pointer variable, a pointer to pointer, and
  `typeof` or `__auto_type` of an application object.
- **Names**: a system, a module, a catalog or an entry is `&NAME`, an array is `NAME`, and an absent array is `((void*)0)`. A
  name is looked up in the same unit first, else as the one non-static definition in another unit; it must be of the member's
  type (`symbol-not-found`, or `value-form` for another spelling). Catalogs and entries are read by the catalog scanner
  ([catalog.md](catalog.md)), which gives their names; the slots of a module are a list of entries and nulls. Two module
  objects of one name in different units are `module-name-twice`.
- **Initializers**: one style per initializer. All designated (`.member = value`, each member once, `initializer-form`
  otherwise) or all positional with exactly the type's member count (`member-count`), never mixed (`mixed-initializer`). A
  row of an array is a braced initializer (`row-form`). Members it leaves out are zero.
- **Numbers**: kinds, `most`, the slot of a bind, route ends and counts are integer expressions as the catalog scanner reads
  them, from 0 to 65,535 (`step_bytes` to 2^32 - 1), else `value-form`. Strings are literals. A count is the idiom
  `sizeof x / sizeof x[0]` of its own array or a number equal to that array's length (`count-mismatch`); an absent array has
  count 0.
- **Not read**: `least`, `entry`, `handle`, `fold`, `offset`, `bytes` (of reads and selectors), `state`, `initial`,
  `state_bytes`, `scratch_bytes`, `backfill`, `inbox_bytes`, `inbox_inputs`. The product's own checks and the generated
  glue (G4) cover them.

Every number read gets a check `(__typeof__(((T *)0)->member))(EXPRESSION) == VALUE`, so the value is the one stored in the
member, and every array read gets `sizeof x / sizeof x[0] == LENGTH`. The judge checks the rest: that kinds resolve, that
`most` is 1 to 65,535 (`emit-most`), and the rules of [events.md](events.md).

## Output
The document of the judge (schema 1): `applications`, the `modules` the instances name (each once, by its C object), and
`findings`, each `{rule, object, detail}`. With any finding, `applications` and `modules` are empty.

## Tests
- `native/scan/wiring_tests/wiring_test.c` (`wiring_cases`, run by `native/tools/test.sh`) reads `vectors/cases.txt`,
  tab-separated. `case NAME UNITS` scans the units (each after `vectors/prelude.i`) and compares the document with
  `NAME.json` and each unit's check file with `NAME.K.confirm`. `fault RULE UNITS FROM INTO` plants a fault in the first unit
  and requires the finding `RULE` and no application. Every rule has one, and the green case is the wiring of the judge's
  `green` case, in designated (`shop.i`) and positional (`bank.i`) form.
- `native/scan/wiring_tests/compile_check` compiles each `.confirm` vector, and each fault of `vectors/plants` planted in one
  must fail with the assertion it names.
