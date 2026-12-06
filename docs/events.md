# Event modules: the generated glue (G4)

A module of a product built on events (#451) talks to its runtime through a few tables: one row for each kind it handles, the
kinds each handler may emit and how many, the selectors of its state and the kinds folded into each, the selectors it reads, and
its slots. Today an author writes these tables, the thunks that copy an event out of its bytes, the read accessors and the emit
functions by hand, in two glue files of a fixed shape. G4 generates both files from the declared wiring instead. A module that
emits or reads anything the wiring does not declare then does not compile, because the function it would call does not exist.

This page covers the generator `event_glue` (G4a), the macro `c_event_module` (G4c) and what an author may use of the contract
(G4d). The other steps:

| Step | What | After |
|---|---|---|
| G4b | the catalog scanner writes what the generator reads of each entry (below), schema 4 | the catalog form (#507, PR #514) |
| G4c | `c_event_module` in `rules/c.bzl` (below) | the catalog wiring (#516) |
| G4d | `raw-contract-call` (below): the author's files of a `c_event_module` use only what the contract allows, so the generated glue cannot be bypassed | G4c |
| G4e | slot arrays: the wiring declares an array of slots with its length, and the glue writes bounds-checked `<module>_<array>_bound(view, index)` and `<module>_<array>_emit(..., index)`, and `<module>_<slot>_bound(view)` for a single slot | G4d |

It is not parity work: the gate at `64b6e93` had nothing like it.

## The command

```sh
event_glue --module counts.counter --prefix counter --header counts/counter_glue.h \
  --include ev/ev_contract.h --include counts/counts_catalog.h --include counts/counter.h \
  --catalog counts.json --catalog rt.json --state counter_state --scratch counter_scratch \
  --slot roll.present --slot '*answer' \
  --handle 'counts.add counts.added:1 counts.refused:2 roll.present:1 *answer:3' --handle rt.started \
  --selector 'counts.totals totals counter_totals counts.added counts.add' --selector 'counts.book book counter_book' \
  --read 'counts.totals counter_totals totals' --read 'counts.book counter_book book' \
  --out-h counter_glue.h --out-c counter_glue.c
```

- `--module`: the descriptor's name, words of `[a-z][a-z0-9_]*` joined by dots. `--prefix`: the C prefix of every generated
  name, one such word.
- `--header`: the path the generated source includes its header by. `--include`: the headers the generated header includes, in
  order: the contract, the catalogs, the module's own header with its state and selector types.
- `--catalog`: a scan of a catalog (below), once per catalog. An entry may be in several scans, such as a library entry that a
  subsystem catalog lists, if they agree on it.
- `--state`, `--scratch`: the module's state and scratch types, for `.state_bytes` and `.scratch_bytes`; left out, the fields
  are 0.
- `--slot`, in slot order: an entry, or `*NAME` for an open slot, whose entry the system binds.
- `--handle ENTRY [EMIT:MOST ...]`: a kind the module handles and each kind its handler may emit, with the most per call (1 to
  65,535). An emit is an entry or `*NAME` of an open slot.
- `--selector NAME MEMBER TYPE [ENTRY ...]`: a selector of the state: its name, the member of the state type it is, the
  member's type, and the entries folded into it. With no entry the selector is constant.
- `--read SELECTOR TYPE WORD`: a selector the module reads, its type, and the word of its accessor.

The words of a wiring value are separated by one blank. Every bad input is refused, `event_glue: error: ...` and exit 1, and
nothing is written: see `native/generate/event_glue_tests/refusals` for each refusal and its message. A command line it cannot
parse is exit 2.

## What it reads of a catalog scan
The generator reads the JSON of `rigor-scan catalog_scan` ([catalog.md](catalog.md)): `schema` (4), `scope`, `head`, `findings`,
and for each entry `index`, `name`, and the four fields schema 4 adds: `object` (the C name of its `ev_entry`), `layout` (the
struct of its fixed part, a typedef name or `struct NAME`), `fixed_bytes` and `tail` (`none`, `text` or `records`). A scan with
findings, or without a head, is refused: glue is generated only for a catalog that scans. The generator's tests use scans
written by hand; `selftest/event_module.sh` uses the scanner's own.

The scope of a catalog that gives its entries kinds is 0 (the runtime), 1 to 5 (a subsystem) or 15 (foreign); 16 is a library
catalog. Any other scope is refused: 14 is the scope of the slots, and a catalog of that scope would give its entries the kinds of
the slots. An entry's kind is `scope * EV_SCOPE_KINDS + index`. An entry of a library catalog has no kind of its own, so a
module names it only through a slot (`EV_SCOPE_SLOT * EV_SCOPE_KINDS + i`), and the runtime relocates it. The generator does not
know the contract's numbers, so the generated source asserts them for each kind it uses: the scope is not `EV_SCOPE_SLOT`, the
index is below `EV_SCOPE_KINDS`, and the kind is below `EV_NO_KIND`; and the slots' kinds are below `EV_NO_KIND` too.

## What it writes
The header holds the slot enum, the descriptor's declaration, the read accessors and emit functions, and the declarations of the
handlers and folds the author writes. The source holds, in this order:

- an enum of the absolute kinds it uses;
- `_Static_assert(sizeof(T) == N, ...)` for every struct the glue copies, with `N` from the scan, so a module compiled with
  another layout than the scanner computed does not build, and the assertions of each kind above;
- one thunk per handler and per fold, which copies the fixed part into a local of the entry's struct with `memcpy`, and for a
  fold of an entry with a tail also passes the tail as an `ev_bytes`;
- the tables: slots, the emits of each handler, handlers, the folds of each selector, selectors, reads, and the descriptor
  `<prefix>_module`, the one object that is not static;
- the read accessors, which return `ev_view_state(view, k, sizeof(T))` for the read in row `k`;
- one emit function per kind emitted. Without a tail it reserves the fixed part, copies, commits and returns `bool`. With a tail
  it reserves the fixed part and the tail, copies the fixed part and returns the tail for the author to fill and commit. A tail
  so long that the sum would pass `UINT32_MAX` asks the runtime for `UINT32_MAX` bytes, which it refuses, instead of wrapping.
  An open slot that an emit row names gets `<prefix>_emit_<NAME>(out, view, bytes)`, which reserves `bytes` of the kind the
  system bound to that slot, for the author to fill and commit. A slot that no emit row names has no function. Which handler may
  emit which kind is in each handler's emits table, and the runtime checks it on every reserve, as it does for hand-written glue.

The names of the generated functions use the word of an entry. That word is its name without the first word when the first
word is that of the module or `rt`, and otherwise the whole name, with dots made underscores. So `counts.added` in the module
`counts.counter` gives `counter_emit_added`, and `roll.present` gives `counter_emit_roll_present`. Two entries with the same word
in one module are refused.

The output is a pure function of the arguments and the scans. It names no path but `--header` and `--include`, and it has no
comments.

## The macro `c_event_module` (G4c)

```starlark
c_event_module(
    name = "counter",
    module = "shop.counter",
    srcs = ["counter.c"],
    contract = ["shop/ev.h"],
    headers = ["counter.h"],
    exported_deps = [":shop"],
    includes = ["shop/ev.h", "shop/shop.h", "shop/counter.h"],
    catalogs = {"shop.orders": ["//shop:shop", "shop/shop.c"]},
    state = "counter_state",
    handles = {"orders.placed": {"orders.taken": 1}},
    selectors = {"shop.seen": ["seen", "counter_seen", "orders.placed"]},
    reads = {"shop.seen": ["counter_seen", "seen"]},
)
```

It makes one library, `name`, of the author's `srcs` and `headers` and of the glue `<package>/<name>_glue.h` and `<name>_glue.c`.
One action per module and mode runs `event_glue` with the wiring of the attributes: `name` is the prefix and `module` the
descriptor's name. The other attributes map to the options of the command above: `includes` to `--include`, `state` and
`scratch` to `--state` and `--scratch`, and `slots` to `--slot`. Each key of `handles` is a `--handle` row, with its emits and
the most per call. Each key of `selectors` is a `--selector` row: the member, the type and the folded entries. Each key of
`reads` is a `--read` row, in row order. A value that is not of this shape, or a word with a blank, fails the analysis; every
other fault of the wiring is the generator's refusal, a build error.
`contract` lists the product-relative paths of the contract's headers; it is required, and the structure facts of the module
check its use (G4d, below).

`catalogs` names each catalog the module uses as `catalogs.toml` does: the library that compiles it and the source that defines
it. For each one the macro declares a `c_catalog_unit` ([catalog.md](catalog.md), "The wiring"), and the generator reads its
`scan.json` of the same mode. The scan therefore reads the units as that mode compiles them, and the glue is generated anew
when a catalog changes. The `_Static_assert`s of the glue still catch a module that sees another layout than the catalog's own
units do.

The glue is compiled with the author's sources under the sealed flags, and the facts scan it as they scan `srcs` (as for
`c_catalog`). It is not a file of the package: neither `rigor structure` nor the mutants see it, since `<name>_csrc` and
`<name>_mutsrc` list the author's files only. The program comes from `gate//native:event_glue`, one of the programs of the
gate a grading tree receives.

`selftest/event_module.sh` builds a module of its own in release and san. It checks that the glue declares the emit of the
wiring and that the structure and mutant inputs hold the author's file only. It then checks two failures: a handler that calls
an emit the wiring does not declare does not build, and neither does a module whose catalog header gives a struct another field
when the glue includes it, which is what the scan does not see.

## What an author may use of the contract (G4d)

The glue is the only code of a module that may reach the runtime's tables. With `contract` set, `structure_scan` reads the
module's own files (its `srcs` and `headers`; the glue, the catalogs and other libraries are not its own) and writes each use of a
declaration of the contract headers into the facts as `contract_uses`. `rigor structure` reports each as `raw-contract-call`
(error), with `use` and `name`. The scanner works on clang's AST, so a macro hides nothing, and a member of an author's struct
that has the name of a contract member is not a use.

What the contract allows:

- the types `ev_head` and `ev_bytes`, and their members;
- the types `ev_view`, `ev_out` and `ev_view_read`, only behind a pointer;
- the functions `ev_commit`, `ev_scratch`, `ev_view_tail`, `ev_view_blob`, `ev_view_system`, `ev_view_base` and
  `ev_time_known`;
- every enumerator.

What is a `use`, besides those:

| `use` | What |
|---|---|
| `call` | a reference to another function of the contract (`ev_reserve`, `ev_view_state`, `ev_view_kind`, ...) |
| `reference` | a reference to an object of the contract |
| `redeclaration` | a function or object of the contract declared again |
| `member` | a member of a contract struct but `ev_head` and `ev_bytes` (`out->commit`, `view->reads`) |
| `type` | another type of the contract in a declaration, a cast, a compound literal or `sizeof` (`ev_module`, `ev_handler`, `ev_commit_fn`, ...) |
| `object` | `ev_view`, `ev_out` or `ev_view_read` as an object, a parameter, a member, a return value or a typedef, not behind a pointer |
| `literal` | a compound literal or an initialiser list of one of them |
| `size` | `sizeof` or `_Alignof` of one of them |
| `arithmetic` | `+`, `-`, `+=`, `-=`, `++`, `--` or an index on a pointer to one of them |
| `cast` | a conversion to a pointer to one of them from a pointer of another type or an integer, explicit or implicit (`ev_out *out = buffer;`); a null pointer constant is not one |

`ev_out` and `ev_view` are complete in the contract, and `ev_commit` is allowed: an author who could make an `ev_out` of their
own could hand the runtime's commit a table of their choice. So the only `ev_out` and `ev_view` a module sees are those its
handlers are given.

Measured on a product of 105 modules with hand-written glue (835 author sources; its contract is two headers, the runtime's
functions and its tables): 204 uses. 120 are `ev_module` in the modules' headers, which the generated glue header declares
instead. 83 are the runtime's own events (`ev_started`, `ev_step_refused`) and their members, whose types belong in a
catalog. One is a call of `ev_view_kind`, which slot arrays (G4e) replace.

Tests: the scan cases `contract-uses` (one use of each kind, the allowed uses beside them, a header of the module and one that is
not) and `contract-uses-own-only` in `native/tests/cases/scan/unit-structure_scan.cases`; the judge cases
`struct-contract-uses` and `struct-contract-use-kind` in `native/tests/cases/judge/struct.cases`; and steps 2 and 5 of
`selftest/event_module.sh` (the fixture has no use, and a call of `ev_reserve` is one).

## What the generated code relies on
The product owns its contract header (owner decision of 2026-12-02, #451). The glue uses these names of it: `ev_head` (with
`len`), `ev_bytes` (`bytes`, `len`), `ev_view`, `ev_out`, `ev_entry`, `ev_emit`, `ev_handler`, `ev_fold`, `ev_selector`,
`ev_read`, `ev_module` and their fields as the tables above set them, `ev_reserve`, `ev_commit`, `ev_view_state`,
`ev_view_kind`, `EV_SCOPE_KINDS` and `EV_SCOPE_SLOT`. A contract header without one of them fails the module's build, not the
generator.

The glue header includes the author's headers, so a macro there could change what the glue means: `#define
counts_refused_entry counts_added_entry` would route one entry to another, and a function-like `ev_commit` could call
something else. The source therefore follows its includes with an `#ifdef NAME` / `#error` pair for every identifier that the
glue's header or source spells, except C's keywords and the standard names `_Static_assert`, `_Bool`, `UINT32_MAX` and
`offsetof`: a module whose headers define one of them as a macro does not build (`native/generate/glue_guards.c`).

## Tests
`native/generate/event_glue_tests/run OUT_DIR` (from `native/tools/test.sh`) runs `event_glue` of `OUT_DIR` on a module of
its own, `counts.counter`:

- the glue it writes is `counts/counter_glue.h` and `counter_glue.c.expected`, byte for byte;
- the glue builds under `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wcast-qual` and the other flags of the script,
  with `-Werror`, linked with the author's handlers (`counts/counter_on.c`) and `harness.c`. The harness checks the rows of every
  table, a handler and a fold with a tail called through the tables, every kind of emit function (the tail at `UINT32_MAX`
  included, and an open slot), and the accessors. The reads are listed in another order than the selectors, and two of them have
  one type, so an accessor that reads the wrong row is caught even where the size check of `ev_view_state` cannot see it;
- each assertion fails the build when it should: a struct changed behind the scan, a contract whose `EV_SCOPE_SLOT` is the
  scope of a catalog, an index of 5,000 with 4,096 kinds per scope, and the kind 15 * 4,096 + 4,095, which is `EV_NO_KIND`;
- a handler that calls an emit function the wiring does not declare fails the build, and so does one that calls the function
  of an open slot that no emit row names;
- an author's header that defines a name the glue spells as a macro (an entry, a catalog type, `ev_commit` as a function-like
  macro, `memcpy`, the descriptor, a selector type) fails the build on its guard;
- every line of `refusals` is refused with its message.

The contract header of the tests (`ev/ev_contract.h`) is the gate's own copy of the shapes, not a product's file.
