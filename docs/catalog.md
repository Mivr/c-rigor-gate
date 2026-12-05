# Event catalogs: the layout scanner (#436)

A product built on events keeps the layout of every event kind in an append-only catalog: an entry never changes once
added, and a catalog only grows. This page is the scan part of that check: `rigor-scan catalog_scan` reads one catalog
and computes, without the compiler, the layout of every entry, its hash and the chain head. The judge that compares the
scan with the product's lock file and with the base commit (`entry-changed`, `entry-removed`, `entry-reordered`,
`lock-stale`, `lock-not-extending-base`) comes next and is not built yet. Nothing in a grade calls the scanner yet.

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
    {.name = "people.added", .layout = "people_added", .external = 1, .tail_max = 200, .ranges = {{"kind", 1, 4}}},
    {.name = "people.removed", .layout = "people_removed", .external = 0},
};
```

- **The descriptor** is the one array whose element type is named `catalog_entry` and that has an initializer. The product
  defines `struct catalog_entry` (or a typedef of that name) itself; the scanner reads only the initializer. The order of
  the rows is the order of the catalog.
- **A row** uses designated initializers only, with literal values: `.name` (a string, `[a-z][a-z0-9_.]*`, at most 128
  bytes, unique), `.layout` (a string: the tag or typedef name of the entry's struct), `.external` (0 or 1),
  `.tail_max` (the largest number of tail elements, only for an entry with a tail) and `.ranges` (optional: `{"field",
  low, high}` for an integer field that is not an array). A literal is a string without escapes, or a decimal or hex
  integer with an optional `u`/`l` suffix, a leading `-`, and at most one pair of parentheses around it (so a macro like
  `#define MAX (200)` works). An enumerator, an expression or two joined strings are refused.
- **The tail** is a flexible array member, the last field: `uint8_t name[]`, or `uint32_t pairs[][2]` for a list of a
  fixed record of integers. What the tail holds beyond its element type is not described yet (the design's open
  question on the catalog source format).

The scanner reads the preprocessed text (`clang -E`) of the header, so macros are expanded and the build decides the
includes. It skips line markers and pragmas, and comments if there are any. A byte that is not visible ASCII outside a
literal, or a comment or literal that does not end, stops the scan (exit 1, `ScanError`).

## Layout rules
The layout rules leave nothing to the compiler, so the scanner can compute every offset itself. A broken rule is a finding
with the rule's name; the lock judge will report it as `entry-layout-rule`.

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

`_Static_assert` inside a struct is allowed and ignored. Field alignment is the size of the field's integer type, which
is what every target the gate builds for does; little-endian is assumed and not checked here.

## Descriptor rules
| Rule | When |
|---|---|
| `descriptor-missing`, `descriptor-twice` | no array of `catalog_entry` with an initializer, or more than one |
| `descriptor-form` | a row that is not a braced list |
| `descriptor-not-designated` | a value without `.key =` |
| `descriptor-unknown-key`, `descriptor-key-twice`, `descriptor-missing-key` | a key other than the five above, one given twice, or no `name`, `layout` or `external` |
| `descriptor-not-literal`, `descriptor-not-boolean` | a value that is not a literal of its kind, or `external` other than 0 and 1 |
| `name-form`, `name-twice` | an entry name outside the form, or used by an earlier row |
| `layout-not-found`, `layout-ambiguous` | no struct of that tag or typedef name at the top level, or two different ones |
| `range-field` | a range of a field that does not exist, is an array or is the tail |
| `range-reversed`, `range-outside-type`, `range-twice` | low above high, a bound outside the field's type, a field given twice |
| `too-many-entries` | more than 65,536 rows (the index on the wire is 16 bits) |

## Entry hash and chain
The entry hash is the SHA-256 of this text, one line per item, numbers in decimal:

```
catalog-entry 1
name people.added
field person uint32_t 0 4
field name_length uint16_t 4 2
field kind uint8_t 6 1
field reserved uint8_t 7 1
tail name uint8_t 200
```

A field line is `field NAME TYPE OFFSET SIZE`, where `TYPE` is the integer type followed by the array sizes
(`uint16_t[2][3]`). The last line is `tail NAME TYPE MAX` or `tail none`. The name of the C struct, the descriptor's
`external` and ranges, whitespace, comments and the spelling of the source are not part of it: a reformatted struct
gives the same hash, and any change of a name, type, offset, size or tail gives another.

The chain is `h(0) = SHA-256(scope)` and `h(n) = SHA-256(h(n-1) || entry hash(n))` over the 32-byte digests. The scope
is given by the caller (`--scope`), not by the product.

## Output
```sh
rigor-scan catalog_scan --scope club.people --in people.i --out people.json
```
One JSON document: `schema` (1), `scope`, `length` (the rows), `head`, `entries` and `findings`. Each entry has `index`,
`name`, `layout`, `external`, `fields` (`name`, `type`, `offset`, `size`), `fixed_size`, `tail` (`name`, `type`, `offset`,
`element_size`, `max`, or null), `ranges` (`field`, `min`, `max`, as decimal strings so that 64-bit bounds stay exact),
`hash` and `chain`. A finding has `rule`, `index`, `entry`, `field` and `detail` (null where it does not apply).

**Fail closed.** An entry with any finding has no hash; from the first entry without a hash on, there is no chain value,
and `head` is null. The output names no path and no line, so it is the same for a reformatted source. Exit 0 with findings,
1 for an input it cannot read or scan, 2 for a wrong command line.

## What it cannot see
- It trusts the names of the integer types. A product that defines its own `uint32_t` is not caught here; the generated
  code of a later step asserts every computed size and offset with `_Static_assert`, so the compiler confirms the scan.
- The lowest `int64_t` value cannot be written as one literal, so a range cannot start there.
- Only top-level structs are layouts; one defined inside a function is not found (`layout-not-found`).

## Tests
`native/scan/catalog_tests/catalog_test.c` scans every vector of `native/scan/catalog_tests/vectors/cases.txt`
and compares the result with the vector's `.json` byte for byte; one pair is the same catalog formatted two ways and must give
the same document. It also checks inputs the lexer refuses and a catalog of 65,537 rows. Run it with the directory
`native/scan/catalog_tests` as its argument. It joins CI when the gate's own tests move into this repository.
