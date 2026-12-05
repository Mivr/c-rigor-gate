# Event catalogs: the layout scanner (#436) and the lock judge (#471)

A product built on events keeps the layout of every event kind in an append-only catalog: an entry never changes once
added, and a catalog only grows. `rigor-scan catalog_scan` reads one catalog and computes, without the compiler, the
layout of every entry, its hash and the chain head. `rigor-scan catalog_confirm` writes a check file from that scan, and
the judge `catalog` checks the scan against the compiler, against the product's lock file and against the merge base.
The judge is registered but not part of a grade yet: `gate/order.txt` and `rules/grade.bxl` do not name it, and the
actions that would give it its inputs come with the wiring (after E1's).

It is not parity work: there is no earlier version to compare with.

## The catalog source (proposal)
A catalog is one C header of the product. Each entry is a struct for the fixed part of the event, and one row of a
descriptor array gives what a struct cannot say:

```c
typedef struct {
    uint32_t person;
    uint16_t name_length;
    uint8_t kind;
    uint8_t reserved;
    uint8_t name[];
} people_added;

struct people_removed {
    uint64_t when;
    uint32_t person;
    uint32_t reserved;
};

static const struct catalog_entry people_catalog[] = {
    {.name = "people.added", .layout = "people_added", .external = 1, .tail_max = 200, .tail = "text",
     .tail_count = "name_length", .ranges = {{"kind", 1, 4}}},
    {.name = "people.removed", .layout = "people_removed", .external = 0},
};
```

- **The descriptor** is the one array at file scope whose element type is named `catalog_entry` and that has an initializer. The product
  defines `struct catalog_entry` (or a typedef of that name) itself; the scanner reads only the initializer. The order of
  the rows is the order of the catalog.
- **A row** uses designated initializers only, with literal values: `.name` (a string, `[a-z][a-z0-9_.]*`, at most 128
  bytes, unique), `.layout` (a string: the tag or typedef name of the entry's struct), `.external` (0 or 1),
  `.tail_max` (the largest number of tail elements, only for an entry with a tail), `.tail`, `.tail_record` and
  `.tail_count` (below) and `.ranges` (optional: `{"field",
  low, high}` for an integer field that is not an array). A literal is a string without escapes, or a decimal or hex
  integer with an optional `u`/`l` suffix, a leading `-`, and at most one pair of parentheses around it (so a macro like
  `#define MAX (200)` works). An enumerator, an expression or two joined strings are refused.
- **The tail** is a flexible array member, the last field. Its row says what it holds:
  - `.tail = "text"` or `"bytes"`: a `uint8_t` tail, UTF-8 text or opaque bytes;
  - `.tail = "records"`: a tail of integers (`uint32_t items[]`, `int32_t points[][2]`), or of a record struct named by
    `.tail_record` (`pair items[]` with `.tail_record = "pair"`). The record is a struct at file scope that follows the
    layout rules, has no tail of its own and is used only as the tail;
  - `.tail_count = "field"`: the unsigned integer field of the fixed part that holds the number of tail elements. Its
    type must hold `.tail_max`.

  An entry without a tail has none of the three keys.

The scanner reads the preprocessed text (`clang -E`) of the header, so macros are expanded and the build decides the
includes. It skips line markers and pragmas, and comments if there are any. A byte that is not visible ASCII outside a
literal, a digraph (`<:`, `:>`, `<%`, `%>`, `%:`), a directive other than a line marker or a pragma, or a comment or
literal that does not end, stops the scan (exit 1, `ScanError`).

## Layout rules
The layout rules leave nothing to the compiler, so the scanner can compute every offset itself. A broken rule is a finding
with the rule's name; the judge reports it as `entry-layout-rule`.

| Rule | When |
|---|---|
| `not-fixed-width` | a field type other than `uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`, `int8_t`, `int16_t`, `int32_t`, `int64_t` (`int`, `char`, `size_t`, ...) |
| `floating` | `float`, `double`, `_Complex` |
| `pointer` | a `*` in a declarator |
| `bit-field` | a `:` in a declarator |
| `nested-type` | a `struct`, `union` or `enum` field |
| `qualifier` | `const`, `volatile`, `_Atomic`, `restrict` and storage classes |
| `attribute` | `__attribute__`, `_Alignas`, `[[...]]` on the struct or a field |
| `union` | the layout is a union |
| `array-size` | an array size that is not one positive integer literal, or `[]` that is not the first dimension |
| `declarator-form` | a declaration without a field name, or with anything after the name but array sizes |
| `tail-not-last` | a flexible array member followed by another field |
| `implicit-padding` | a field whose offset is not a multiple of its size, a fixed part whose size is not a multiple of its largest field, or a tail whose element is not aligned at the end of the fixed part. Padding must be explicit fields (`uint8_t reserved[3]`) |
| `empty-fixed-part` | no field before the tail |
| `too-large` | the 32-byte header, the fixed part and `tail_max` elements of the tail together are more than 65,536 bytes |
| `tail-without-maximum` | a tail and no `.tail_max`, or 0 |
| `maximum-without-tail` | a `.tail_max` and no tail |
| `tail-kind` | a tail without `.tail`, or an unknown one; `text` or `bytes` for a tail that is not `uint8_t`; `records` for a `uint8_t` tail |
| `tail-record` | `.tail_record` without `records`; a tail that is not of the record type; a record that is not readable, has a tail, or is used other than as the tail |
| `tail-count` | no `.tail_count`, or a field that does not exist, is an array, is signed or cannot hold `.tail_max` |
| `tail-key-without-tail` | `.tail`, `.tail_record` or `.tail_count` for an entry without a tail |
| `type-redefined` | the header declares one of the eight integer type names itself (outside the system headers) |

`_Static_assert` inside a struct is allowed and ignored. Field alignment is the size of the field's integer type, which
is what every target the gate builds for does, and little-endian is assumed; the judge checks the scan against the
compiler.

## Descriptor rules
| Rule | When |
|---|---|
| `descriptor-missing`, `descriptor-twice` | no array of `catalog_entry` with an initializer, or more than one |
| `descriptor-form` | a row that is not a braced list, or a descriptor that is not at file scope |
| `descriptor-not-designated` | a value without `.key =` |
| `descriptor-unknown-key`, `descriptor-key-twice`, `descriptor-missing-key` | a key other than the five above, one given twice, or no `name`, `layout` or `external` |
| `descriptor-not-literal`, `descriptor-not-boolean` | a value that is not a literal of its kind, or `external` other than 0 and 1 |
| `name-form`, `name-twice` | an entry name outside the form, or used by an earlier row |
| `layout-not-found`, `layout-ambiguous` | no struct of that tag or typedef name at file scope; two different ones, or one defined also inside a function or a parameter list |
| `range-field` | a range of a field that does not exist, is an array or is the tail |
| `range-reversed`, `range-outside-type`, `range-twice` | low above high, a bound outside the field's type, a field given twice |
| `too-many-entries` | more than 65,536 rows (the index on the wire is 16 bits) |

## Entry hash and chain
The entry hash is the SHA-256 of this text, one line per item, numbers in decimal:

```
catalog-entry 2
name people.added
field person uint32_t 0 4
field name_length uint16_t 4 2
field kind uint8_t 6 1
field reserved uint8_t 7 1
tail name uint8_t 200 text name_length
```

A field line is `field NAME TYPE OFFSET SIZE`, where `TYPE` is the integer type followed by the array sizes
(`uint16_t[2][3]`). The last line is `tail NAME TYPE MAX KIND COUNT` or `tail none`; for a record tail, `TYPE` is the
record's name and a line `record NAME TYPE OFFSET SIZE` follows for each field of the record. The name of the C struct, the descriptor's
`external` and ranges, whitespace, comments and the spelling of the source are not part of it: a reformatted struct
gives the same hash, and any change of a name, type, offset, size or tail (its kind, count field and record included)
gives another. Version 1 of this text (#436) had no kind, count or record; no catalog was locked with it.

The chain is `h(0) = SHA-256(scope)` and `h(n) = SHA-256(h(n-1) || entry hash(n))` over the 32-byte digests. The scope
is given by the caller (`--scope`), not by the product.

## Output
```sh
rigor-scan catalog_scan --scope club.people --in people.i --out people.json
```
One JSON document: `schema` (2), `scope`, `source_sha256` (of the input bytes), `descriptor` (the name of the descriptor
array, or null), `length` (the rows), `head`, `entries` and `findings`. Each entry has `index`, `name`, `layout`,
`layout_type` (the C type: the typedef name, or `struct TAG`), `external`, `fields` (`name`, `type`, `offset`, `size`),
`fixed_size`, `alignment`, `tail` (`name`, `type`, `offset`, `element_size`, `max`, `kind`, `count_field` and `record`,
which is null or the record's `type`, `size`, `alignment` and `fields`; or null for no tail), `ranges` (`field`, `min`,
`max`, as decimal strings so that 64-bit bounds stay exact), `hash` and `chain`. A finding has `rule`, `index`, `entry`,
`field` and `detail` (null where it does not apply).

**Fail closed.** An entry with any finding has no hash; from the first entry without a hash on, there is no chain value,
and `head` is null. The output names no path and no line, so it is the same for a reformatted source. Exit 0 with findings,
1 for an input it cannot read or scan, 2 for a wrong command line.

## The check file
```sh
rigor-scan catalog_confirm --scan people.json --in people.i --out confirm.c
```
writes the input followed by one `_Static_assert` for each fact of the scan that the compiler can confirm: the number
of rows of the descriptor, and the size, alignment, field offsets, field sizes and field types of every entry and
record. A scan with any finding, or of another input (`source_sha256`), gets no check file (exit 1). A failed assertion
names the fact (`catalog: offset people.added.kind`). The file uses no macro, so it is compiled as preprocessed C
(`-x cpp-output`) for the target of every build mode; this is how the judge checks the scan against the compiler.

## The lock file
The product keeps one lock file per catalog, committed beside it. It is ASCII, one item per line, each line ended by LF,
with no blank line, comment or trailing space:

```
rigor-catalog-lock 1
scope club.people
entry 0 people.added 3f2c...(64 hex digits)
entry 1 people.removed 9a41...
head 2 7be0...
```

`entry INDEX NAME HASH` lists the entries in order, and `head LENGTH CHAIN` gives the chain at the end. A lock whose head
is not the chain of its entries is not a lock. The product does not write it by hand:

```sh
rigor-scan catalog_lock --scan people.json --out subsystems/people/catalog.lock
```

writes the lock of a scan (exit 0). A scan with findings, or one whose head is not the chain of its entries, has no
lock (exit 1, `ScanError`).

## The judge `catalog`
The gate, not the product, lists the catalogs of a product in `products/<p>/catalogs.toml`:

```toml
[[catalog]]
scope = "club.people"                   # seeds the chain
header = "subsystems/people/catalog.h"   # the catalog source
target = "//subsystems/people:catalog"   # the library whose flags preprocess the header
lock = "subsystems/people/catalog.lock"
```

A key other than these four, two catalogs with one scope, header or lock, a scope outside `[a-z0-9_.-]`, a header that is
not a `.h` file, or a path outside the product is an internal error (exit 2), as for any defect of the gate's own files.

Its roles are all optional; without `catalogs` the result is PASS with the info finding `not-applicable`.

| Role | What |
|---|---|
| `catalogs` | the file above |
| `scans` | a directory with, for each scope, a directory per graded build mode (`release`, which is required, `san`, `msan`, `tsan`, `android`): `SCOPE/MODE/scan.json`, the scan of that mode's `.i`, and, for a scan without findings, `SCOPE/MODE/confirm.json` (`{"schema": 1, "compiled": BOOL, "message": TEXT or null}`: whether the check file compiled in that mode, and the first error). The judge reads the release scan and compares the others with it byte for byte. Any other entry is an internal error |
| `tree` | the head checkout of the product |
| `gitfacts` | the git facts of the grade; the judge reads the listing of the head tree |
| `base_locks` | `{"schema": 1, "locks": {LOCK: TEXT or null}}`: each lock at the merge base, or null where there was none |

Findings, for each catalog in the order of the scopes; all are errors but `catalog-removed`:

| Rule | When |
|---|---|
| `entry-layout-rule` | a finding of the scan: `layout_rule`, `index`, `entry`, `field` and `detail` are the scan's |
| `layout-not-confirmed` | the scan in a build mode is not the release one byte for byte (`check` `scan-mode`), or the check file did not compile in a mode (`check` is the failed fact: `size`, `alignment`, `offset`, `type`, `rows` or `byte-order`, or else `compile`; `subject` is what it is about). The comparisons of the scan with the base and the lock are then skipped: the scan is not trusted |
| `entry-changed` | the entry at an index of the base has another hash (`base_hash`, `hash`) |
| `entry-reordered` | the base's entry at `index` is now at `moved_to` |
| `entry-removed` | the base's entry at `index` is gone; `reused_by` names the entry that took its index, if one did |
| `lock-stale` | the lock is not the lock of the scan byte for byte (`detail` names the first line that differs, `expected` is that line of the right lock), or there is no lock (a symbolic link is none), or it is not in the form. A lock that is there but cannot be read is an internal error |
| `lock-not-extending-base` | the lock does not start with the base's lock: another scope, fewer entries, another entry, or another chain at the base's length |
| `catalog-unlisted` | a `.h` or `.c` file of the head tree defines an array of `catalog_entry` with an initializer, and no catalog lists it as its header (`path`) |
| `catalog-removed` (info) | a lock of the base whose path no catalog of the list names |

An entry the scan could not hash ends the comparison with the base at its index, so a broken entry is reported once, as
`entry-layout-rule`, and not again as `entry-changed`. Appending entries is the only change of a catalog that passes. No
`catalog` finding can be baselined.

The judge is not in a grade yet. The wiring writes its inputs: the preprocessed header in every build mode, the scans,
the check file compiled in every mode, and the merge-base locks.

## What it cannot see
- The lowest `int64_t` value cannot be written as one literal, so a range cannot start there.
- Only structs at file scope are layouts.

## Tests
- `native/scan/catalog_tests/catalog_test.c` (built as `catalog_cases`, run by `native/tools/test.sh`) scans every vector
  of `native/scan/catalog_tests/vectors/cases.txt` and compares the result with the vector's `.json` byte for byte. A
  `same` pair is one catalog formatted two ways and must give the same document but for `source_sha256`. A `confirm` line
  compares the check file with the vector's `.confirm`, and an `unconfirmed` line checks that a scan with findings, or of
  another input, gets none. It also checks inputs the lexer refuses and a catalog of 65,537 rows.
- `native/scan/catalog_tests/compile_check` (run by `test.sh`) compiles each `.confirm` vector as preprocessed C after the
  preprocessed `<stdint.h>`: it must compile, and must not once one offset in it is changed. Without a compiler it is skipped.
- `native/tests/cases/judge/catalog.cases`: the judge, one case for each finding, the green cases (a new catalog, the same
  one, an append) and the defects of its inputs.
- `native/tests/cases/scan/catalog.cases`: `rigor-scan catalog_lock`.
