# Event catalogs: the scanner (#436, #507) and the lock judge (#471)

A product built on events keeps the layout of every event kind in an append-only catalog: an entry never changes once
added, and a catalog only grows. `rigor-scan catalog_scan` reads the C definition of one catalog and computes, without
the compiler, every entry's layout, its hash, its ranges and the chain head, and writes a check file that lets the
compiler confirm each value it read. The judge `catalog` checks the scan against the compiler, the product's lock file
and the merge base. The stage `modes` of a grade runs it ("The wiring" below).

The form (#507) is the small common one: the catalog is the product's own runtime data, `ev_field`, `ev_entry` and
`ev_catalog` objects, and the gate reads them under spelling rules of its own. The entry hash (version 3) and the lock
text (version 2) are the product's canonical texts, so the gate and the product compute the same bytes.

It is not parity work: there is no earlier version to compare with.

## The catalog source
Every unit (a preprocessed `.c` file) that defines a catalog, one of its entries, field arrays or libraries is scanned
together. The contract types are spelled exactly like this, once in each unit (`contract-form` otherwise):

```c
typedef struct { const char *name; ev_scalar scalar; ev_role role; uint32_t offset; uint32_t count; _Bool bounded;
                 int64_t low; int64_t high; } ev_field;
typedef struct { const char *name; ev_border border; ev_use use; uint32_t fixed_bytes; const ev_field *fields;
                 uint16_t field_count; ev_tail_form tail; uint32_t tail_max_bytes; uint32_t tail_record_bytes;
                 const ev_field *tail_fields; uint16_t tail_field_count; } ev_entry;
typedef struct ev_catalog ev_catalog;
struct ev_catalog { const char *name; uint16_t scope; const ev_entry *const *entries; uint16_t entry_count;
                    const ev_catalog *const *libraries; uint16_t library_count; };
```

with the enumerators `EV_U8`..`EV_CHAR` (1..9), `EV_PLAIN`, `EV_RESERVED`, `EV_TAIL_PART`, `EV_TAIL_COUNT` (0..3),
`EV_INTERNAL`, `EV_EXTERNAL` (1, 2), `EV_CONSUMED`, `EV_RECORDED_ONLY` (1, 2) and `EV_TAIL_NONE`, `EV_TAIL_TEXT`,
`EV_TAIL_RECORDS` (0..2). An example:

```c
typedef struct { uint64_t order; uint16_t memo_bytes; uint8_t reserved[6]; } orders_placed;
static const ev_field orders_placed_fields[] = {
    {.name = "order", .scalar = EV_U64, .offset = offsetof(orders_placed, order), .count = 1},
    {.name = "memo_bytes", .scalar = EV_U16, .role = EV_TAIL_PART, .offset = offsetof(orders_placed, memo_bytes), .count = 1,
     .bounded = 1, .low = 0, .high = ORDERS_MEMO_MAX},
    {.name = "reserved", .scalar = EV_U8, .role = EV_RESERVED, .offset = offsetof(orders_placed, reserved), .count = 6},
};
const ev_entry orders_placed_entry = {
    .name = "orders.placed", .border = EV_INTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(orders_placed),
    .fields = orders_placed_fields, .field_count = sizeof orders_placed_fields / sizeof orders_placed_fields[0],
    .tail = EV_TAIL_TEXT, .tail_max_bytes = ORDERS_MEMO_MAX};
static const ev_entry *const orders_entries[] = {&orders_placed_entry};
const ev_catalog orders_catalog = {.name = "shop.orders", .scope = 2, .entries = orders_entries,
                                   .entry_count = sizeof orders_entries / sizeof orders_entries[0]};
```

What the scanner reads:

- **Objects**: at file scope, `[static] const ev_field NAME[] = {...};`, `[static] const ev_entry NAME = {...};`,
  `[static] const ev_catalog NAME = {...};` and the lists `[static] const ev_entry *const NAME[] = {...};` and
  `[static] const ev_catalog *const NAME[] = {...};`. A pointer is `&NAME` for an entry or a catalog, `NAME` for a field
  array or a list, or `((void*)0)`. A name is looked up in the same unit first, else as the one non-static definition
  in another unit; field arrays and lists must be in the unit that names them (`symbol-not-found`). Every other
  file-scope use of a resolved name must be its definition or `extern const ev_entry NAME;` (or `ev_catalog`)
  (`symbol-form`).
- **Initializers**: all designated (`.member = value`) or all positional, not mixed (`initializer-form`). A value is a
  string literal without escapes, an enumerator word of its member, a pointer as above, or an integer expression.
- **Integer expressions**: decimal, hex and octal literals with `u`/`l` suffixes, enumerators of the unit, unary `-`,
  binary `+ - *`, parentheses, `sizeof(T)` and `offsetof(T, a.b)` of a layout struct, and nothing else (`value-form`).
  A value outside its member's type is `value-range`. A count is the idiom `sizeof x / sizeof x[0]` of its own array or
  a number equal to that array's length (`count-mismatch`). The offset of a row is `offsetof(T, path)` (`offset-form`).

The scanner reads preprocessed text (`clang -E`), so macros are expanded and the build decides the includes. It skips
line markers and pragmas. A byte that is not visible ASCII outside a literal, a digraph, a directive other than a line
marker or a pragma, or a comment or literal that does not end, stops the scan (exit 1, `ScanError`).

## Layout rules
The struct of a part (the fixed part of an entry, or its tail record) leaves nothing to the compiler, so the scanner can
compute every offset itself.

| Rule | When |
|---|---|
| `not-fixed-width` | a member type other than `uint8_t`..`uint64_t`, `int8_t`..`int64_t`, `char` or a layout struct |
| `floating`, `union`, `pointer`, `bit-field` | `float`, `double`, `_Complex`; a union; a `*`; a `:` |
| `nested-type`, `qualifier`, `attribute` | an `enum` member; `const`, `volatile`, `_Atomic`, storage classes; `__attribute__`, `_Alignas`, `[[...]]` |
| `array-size` | an array size that does not evaluate to 1..65,536, `[]`, or a second dimension |
| `struct-array` | an array of structs |
| `declarator-form` | a declaration without a member name, or with anything after the name but one array size |
| `implicit-padding` | a member whose offset is not a multiple of its alignment, or a struct whose size is not a multiple of its alignment |
| `empty-struct`, `too-large` | no member; a struct of more than 65,536 bytes |
| `layout-not-found`, `layout-ambiguous` | no struct of that tag or typedef name at file scope; two |
| `type-redefined` | the unit declares one of the integer type names itself, outside the system headers |

Nested structs, named or inline, are flattened: a leaf is `a.b`. Alignment is the size of the scalar.

## Entry and catalog rules
| Rule | When |
|---|---|
| `row-name`, `row-type`, `row-count` | a row whose name is no leaf of the struct, whose scalar is not the leaf's, or whose count is not its length |
| `row-missing`, `rows-cover`, `rows-struct` | a leaf without a row; rows whose offsets do not follow each other to the struct's end; rows of two structs |
| `field-name`, `field-twice`, `too-many-fields` | a row name outside `[a-z][a-z0-9_]*` words joined by dots; a name twice; more than 64 rows |
| `scalar`, `alignment` | no scalar, or count 0; an offset that is not a multiple of the scalar |
| `role`, `row-reserved-range` | reserved on a signed or `char` scalar; a tail part or count that is not `u8`/`u16`/`u32` with count 1 in the fixed part; a bounded reserved row |
| `range` | a bounded `char` row, low above high, or a bound outside the scalar |
| `entry-name`, `border` | an entry name of one word; a border or use not given |
| `fixed-bytes`, `record-bytes` | `fixed_bytes` or `tail_record_bytes` not the size of the rows' struct |
| `fixed-too-large`, `too-large` | a fixed part above 256 bytes; header (32), fixed part and `tail_max_bytes` together above 65,536 |
| `tail` | the tail form does not hold: none (no maximum, no part or count row), text (a maximum and a part row), records (one count row, a maximum that is a multiple of the record); or a tail after a fixed part that is not a multiple of 8 |
| `catalog-missing`, `catalog-twice` | no catalog of the given name, or two (a catalog the scanner cannot read counts) |
| `catalog-scope`, `catalog-name` | a scope other than 0, 1..5, 15 or 16; a name not of its scope's form: `rt` for 0, two words for 1..5, `X.foreign` for 15, one word for 16 |
| `entry-count`, `entry-twice` | no entry or more than 4,095; one name twice |
| `library` | libraries on a catalog other than a subsystem one, more than 16, a library entry outside the library's prefix, or a subsystem entry outside its prefix that is not an entry of a listed library |
| `contract-form` | the contract types are not spelled as above, once |

The judge reports each as `entry-layout-rule`, with `layout_rule` set to the rule.

## Entry hash (version 3) and chain
The entry hash is the SHA-256 of this text, each line ended by LF:

```
entry orders.placed
field order u64 0 8 plain
field memo_bytes u16 8 2 part
field reserved u8[6] 10 6 reserved
tail text 32
```

A field line is `field NAME TYPE OFFSET SIZE ROLE`: `TYPE` is `u8`..`u64`, `i8`..`i64` or `char`, with `[N]` when the
count is above 1; `SIZE` is the scalar's bytes times the count; `ROLE` is `plain`, `reserved`, `part` or `count`. Then
`tail none`, `tail text MAX` or `tail records MAX RECORD_BYTES`, and for records a `record NAME TYPE OFFSET SIZE ROLE`
line per record row. Names of C structs, ranges, border and use, and the spelling of the source are not part of it.

The chain is `h(0) = SHA-256(catalog name)` and `h(n) = SHA-256(h(n-1) || entry hash(n))` over the 32-byte digests.

## Output
```sh
rigor-scan catalog_scan --name shop.orders --in orders.i [--in more.i ...] --out orders.json [--confirm DIR]
```
One JSON document: `schema` (4), `name`, `scope` (the number, or null), `length`, `head`, `entries` and `findings`. An
entry has `index`, `name`, `hash`, `chain`, `ranges` (`part`: `field` or `record`, `field`, `low`, `high`, as decimal
strings), and, for the generated glue of a module (#573), `object` (the name of the `ev_entry` object), `layout`
(the type of its fixed part, as the unit spells it: `orders_placed` or `struct orders_placed`), `fixed_bytes` and `tail`
(`none`, `text` or `records`); each is null when the entry has a finding. A finding has `rule`, `index`, `entry`, `field`
and `detail` (null where it does not apply). A scan of schema 3 or without one is not read: the lock tool refuses it and the
judge reports an internal error. The document names no path, so the scans of one catalog
in two build modes are the same bytes when the compiler agrees.

**Fail closed.** An entry with a finding has no hash; from there on there is no chain value, and `head` is null if there is
any finding. Exit 0 with findings, 1 for an input it cannot read or scan, 2 for a wrong command line.

With `--confirm DIR` and no finding, the scanner writes `DIR/K.c` for the K-th unit: the unit followed by one
`_Static_assert` per fact it read there: each value it evaluated, cast to its member's type (`catalog: value`), the type of
each object (`object`), the size, alignment, offsets and member types of each struct (`size`, `alignment`, `offset`,
`type`), and the order and types of the contract members (`member`). It is compiled as preprocessed C
(`-x cpp-output`) for the target of every build mode.

## The lock file (version 2)
```
lock 1 shop.orders 2
0 orders.placed 3f2c...(64 hex digits)
range field memo_bytes 0 32
1 orders.dropped 9a41...
head 2 7be0...
```

The first line is `lock 1 NAME SCOPE` (`library` for 16). Each entry line `INDEX NAME HASH` is followed by its `range
field|record NAME LOW HIGH` lines, fixed rows first. `head LENGTH CHAIN` ends it. Lines are at most 159 bytes. A lock whose
head is not the chain of its entries is not a lock. `rigor-scan catalog_lock --scan orders.json --out orders.lock` writes
the lock of a scan; a scan with findings has none (exit 1).

## The judge `catalog`
The gate lists the catalogs of a product in `products/<p>/catalogs.toml`:

```toml
[[catalog]]
name = "shop.orders"                  # the catalog's name, which seeds the chain
source = "shop/orders/catalog.c"      # the unit that defines it
target = "//shop/orders:catalog"      # the library whose flags preprocess its units
lock = "shop/orders/catalog.lock"
```

A key other than these four, two catalogs with one name, source or lock, a name outside the form, a source that is not a
`.c` file, a lock that is not a `.lock` file, a source or lock in a directory named `tests`, or a path outside the product is
an internal error (exit 2).

Its roles are all optional; without `catalogs` the result is PASS with the info finding `not-applicable`.

| Role | What |
|---|---|
| `catalogs` | the file above |
| `scans` | for each catalog name, a directory per graded build mode (`release`, required, `san`, `msan`, `tsan`, `android`): `NAME/MODE/scan.json`, and for a scan without findings `NAME/MODE/confirm.json` (`{"schema": 1, "compiled": BOOL, "message": TEXT or null}`). The judge reads the release scan and compares the others with it byte for byte |
| `tree` | the product as the grade assembled it: the files of its layout. The judge reads the locks there |
| `gitfacts` | the git facts of the grade. The judge loads them, and no rule reads them since `catalog-unlisted` reads `structure` |
| `structure` | the directory of the modules' structure files (docs/structure.md), as the `structure` judge gets it. `catalog-unlisted` reads each unit's `catalogs`: the objects it defines that hold an `ev_catalog`, by the type clang resolved after preprocessing, and each unit's `catalog_casts`. When `catalogs.toml` lists a catalog, a null role or an empty directory is an internal error, since some module then has sources; a role that names no directory always is |
| `base_locks` | `{"schema": 2, "locks": [{"name": NAME, "path": PATH, "text": TEXT}]}`: every lock at the merge base, by its catalog name |
| `approvals` | the resolved approvals of the grade; a `catalog-removal` or `catalog-move` approval names a catalog |
| `plan` | `{"modes": [MODE, ...], "failed": [{"catalog": NAME, "mode": MODE, "message": TEXT}]}`: the graded modes, `release` first, and the builds that failed. Each catalog needs a directory in `scans` for every mode; without `plan` the judge reads the modes that are there |

Findings, for each catalog in the order of the names; all are errors but an approved `catalog-removed`:

| Rule | When |
|---|---|
| `entry-layout-rule` | a finding of the scan |
| `layout-not-confirmed` | a mode's scan is not the release one (`check` `scan-mode`), or the check file did not compile (`check` is the failed fact: `size`, `alignment`, `offset`, `type`, `value`, `object`, `member`, `byte-order`, or `compile`). The scan is then not trusted |
| `entry-changed`, `entry-reordered`, `entry-removed` | an entry of the base has another hash, moved, or is gone |
| `range-tightened` | an entry of the base has a range now that it had not, a higher low or a lower high (`part`, `field`, `low`, `high`). A range may widen or go |
| `lock-stale` | the lock is not the lock of the scan byte for byte, is missing, or is not in the form |
| `lock-not-extending-base` | the lock does not start with the base's lock: another first line, fewer entries, or another entry line. The head of a lock is the chain of its entries, so the same entries give the base's chain. Range lines are judged by `range-tightened` |
| `catalog-unlisted` | an object that holds an `ev_catalog` (`structure`) is defined in a file that is not a listed source, or in a listed source that defines more than one (`path`, `object`). Each listed source defines exactly its catalog. Every unit the structure judge reads is read, listed sources included, except the units of test code that no other target reaches. Test code is a `c_test`, a `c_fuzz`, and a fixture library (a `c_library` whose units are all under a `tests/` directory). A module of test code is checked like any other when a target that is not test code (a `c_binary`, a `c_sim`, any other `c_library`) reaches it through `deps`, directly or through other modules. Facts of a target with no structure (such as a `c_wasm`) are not read, so such a target reaches nothing here; a module whose structure did not build is `structure-build-failed` of the `structure` judge |
| `catalog-cast` | a unit converts to a pointer to a type that holds an `ev_catalog` or an `ev_entry` from another pointer or an integer, or takes the `sizeof` or `_Alignof` of a type that holds an `ev_catalog` outside a catalog definition (`path`, `line`, `kind` `cast` or `size`, `type`; `structure`'s `catalog_casts`). A catalog is defined as an object, never made from bytes. A row of a header that several units read is one finding. Test code is skipped as for `catalog-unlisted` |
| `lock-moved` | a lock of the base has the catalog's name and another path (`lock`, `base_lock`). The base is matched by catalog name, so the head lock is judged against it at its old path. Moving a lock needs an approval of kind `catalog-move` whose scope is the catalog's name; with one the finding is info |
| `catalog-removed` | a lock of the base whose catalog name no catalog has (`lock`). Removing a catalog needs an approval of kind `catalog-removal` whose scope is its name; with one the finding is info |
| `catalog-not-built` | a mode of the plan has no scans for the catalog (`mode`, `message`: what Buck2 said, or null). Without the release scans nothing else of the catalog is judged |

Appending entries, and widening ranges, are the only changes of a catalog that pass. No `catalog` finding can be baselined.

## The wiring
The stage `modes` (`rules/grade_first.bzl`) declares the judge once the tests built clean in release and san, after
`applicability` in `gate/order.txt`. It needs `toolchain`, `assemble` and `build`; when those did not pass it is NOT_RUN.
The graded modes of a catalog are release, san, msan and tsan, and android when the product has an android library.
A mode whose scan or compile did not build is in the plan's `failed`, with the first lines of what Buck2 said.

- **`catalogs.toml`** lies beside `product.toml`, in the gate, like `architecture.toml`. The driver copies it into the
  grade's inputs, and a grade without it reads nothing of git for catalogs.
- **The merge-base locks:** right after it reads the history, the driver writes `base_locks.json` into the grade's inputs:
  every regular `.lock` file of the merge base outside a directory named `tests` whose text starts with `lock 1 `, with
  the catalog name of that line, its path and its text. A git command that fails stops the grade.
- **The units:** the driver writes the generated package `gate-catalogs` with one target per catalog,
  `c_catalog_unit(name, catalog, source, target)` (`rules/catalog_lock.bzl`). The rule preprocesses every `.c` unit of
  `target` and of each C library of the product that it depends on, with each unit's own compile command of the mode
  (its compilation database). The product never lists units, and a unit that the target does not depend on is never
  read. A `source` that `target` does not compile fails the analysis.
- **Per mode** the rule runs `rigor-scan catalog_scan --confirm` on those units, then `rules/catalog_compile.sh`, which
  writes `confirm.json`. The wrapper compiles `rules/catalog_endian.c` as plain C, then each check file as preprocessed C
  (`-x cpp-output`), after refusing a check file that holds a directive other than a line marker or a pragma (clang 19 honours
  a `#define` even in preprocessed C), with `-std=c17 -fsyntax-only` and only the flags of its own list: the
  mode's target (`toolchains//:check-cc`, or `ndk-check-cc` for android) and flags that change a layout. Nothing of a unit's
  command line reaches it. The first failure ends it, and its message is the compiler's first error from `catalog: ` on.

## Tests
- `native/scan/catalog_tests/catalog_test.c` (`catalog_cases`, run by `native/tools/test.sh`) reads
  `vectors/cases.txt`, tab-separated. `case NAME CATALOG UNITS` scans the units (each after `vectors/prelude.i`) and
  compares the document with `NAME.json` and each unit's check file with `NAME.K.confirm`. `fault RULE CATALOG UNITS FROM
  INTO` plants a fault in the first unit (the first `FROM` becomes `INTO`) and requires the finding `RULE` and no head:
  every rule has one. It also checks inputs the lexer refuses and a catalog of 4,096 entries.
- `native/scan/catalog_tests/compile_check` compiles each `.confirm` vector, and each fault of `vectors/plants` planted in
  one must fail with the assertion of its kind. It needs a compiler (`CC`, else `cc`) and fails without one.
- `native/tests/cases/judge/catalog.cases`: the judge, a case per finding, the green cases and the defects of its inputs.
- `native/tests/cases/scan/catalog.cases`: `rigor-scan catalog_lock`.
- `native/tests/catalog_compile`: the wrapper, with a stand-in compiler and, where `clang` is on the PATH, the real one.
- `native/tests/grade_faults` (`base locks`, `base locks of odd catalogs`): `base_locks.json` and
  the generated package.
- `selftest/catalog.sh`: `c_catalog_unit` in the release and san modes on `selftest/catalog_product`.
