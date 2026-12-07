# Event modules: the generated glue (G4)

A module of a product built on events (#451) talks to its runtime through a few tables: one row for each kind it handles, the
kinds each handler may emit and how many, the selectors of its state and the kinds folded into each, the selectors it reads, and
its slots. Today an author writes these tables, the thunks that copy an event out of its bytes, the read accessors and the emit
functions by hand, in two glue files of a fixed shape. G4 generates both files from the declared wiring instead. A module that
emits or reads anything the wiring does not declare then does not compile, because the function it would call does not exist.

This page covers the generator `event_glue` (G4a). These steps come after it:

| Step | What | After |
|---|---|---|
| G4b | the catalog scanner writes what the generator reads of each entry (below), schema 4 | the catalog form (#507, PR #514) |
| G4c | `c_event_module` in `rules/c.bzl`: the wiring as attributes, one action per module, the author's sources and the glue in one library, the glue not graded as the product's text | the catalog wiring (#516) |
| G4d | `raw-contract-call`: the author's sources of a `c_event_module` call no contract function (`ev_reserve`, `ev_commit`, `ev_view_state`, ...) and reach no table of a view or an output themselves, so the generated glue cannot be bypassed | G4c |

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
findings, or without a head, is refused: glue is generated only for a catalog that scans. Until G4b the scanner writes
schema 3, and the generator's tests use scans written by hand.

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

## What the generated code relies on
The product owns its contract header (owner decision of 2026-12-02, #451). The glue uses these names of it: `ev_head` (with
`len`), `ev_bytes` (`bytes`, `len`), `ev_view`, `ev_out`, `ev_entry`, `ev_emit`, `ev_handler`, `ev_fold`, `ev_selector`,
`ev_read`, `ev_module` and their fields as the tables above set them, `ev_reserve`, `ev_commit`, `ev_view_state`,
`ev_view_kind`, `EV_SCOPE_KINDS` and `EV_SCOPE_SLOT`. A contract header without one of them fails the module's build, not the
generator.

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
- every line of `refusals` is refused with its message.

The contract header of the tests (`ev/ev_contract.h`) is the gate's own copy of the shapes, not a product's file.

# The `events` judge (G5, #648)

G4 makes a module's tables follow its wiring. G5 judges the wiring of a whole application: the rules that hold the borders of an
event architecture. Internal events stay in their subsystem, systems meet only through declared routes, nothing is stored and
then never read, and no step can outgrow its budget. A product can check the same rules in its own tests, but its tests are its
own code. The judge works only from facts the gate extracts itself.

Status: the judge (`native/src/events_*.c`) and its test program (`native/events_test`) exist; it reads scan documents written
by hand. These steps come after it:

| Step | What |
|---|---|
| G5b | the catalog scan writes `border`, `use` and `tail_max_bytes` for each entry (schema 5) |
| G5c | `rigor-scan wiring_scan`: the declarations of an application in C, in a restricted initializer form and confirmed by the compiler, written as the document below. A declaration outside the form is a scan finding, which the judge reports as `wiring-unreadable` |
| G5d | the gate `events` in the grade: the scans as manifest inputs, the rule applying to every application in graded code outside the tests, and the baselinable rules |

`endpoint-names-unknown-event` and `request-without-timeout` need facts that no declaration carries yet (#647).

## What it reads
`events_check(context, WIRINGS, CATALOGS)`:

- `WIRINGS` is a list of wiring scans; with none, or none naming an application, the gate passes with the info finding
  `no-event-application`;
- `CATALOGS` maps each catalog name to its catalog scan ([catalog.md](catalog.md)). The judge reads schema 5 only, and of each
  entry its `index`, `name`, `border`, `use`, `fixed_bytes` and `tail_max_bytes`. A catalog that a scan names and `CATALOGS`
  lacks, or whose scan has findings, makes the application `wiring-unreadable`. The runtime's catalog is `rt`.

A wiring scan is one JSON document; every key below is required and no other key is allowed, and a document of another shape is
an internal error:

```json
{"schema": 1, "findings": [],
 "modules": [{"object": "till_module", "name": "till.till", "slots": ["till.priced", null],
              "handlers": [{"kind": 4096, "emits": [{"kind": 4097, "most": 2}]}],
              "selectors": [{"name": "till.total", "folds": [{"kind": 4097}]}],
              "reads": [{"selector": "till.total"}]}],
 "applications": [{"name": "shop",
   "systems": [{"name": "shop", "step_bytes": 4096, "foreign": "shop.foreign",
                "subsystems": [{"name": "till", "catalog": "shop.till",
                                "instances": [{"module": "till_module", "binds": [{"slot": 1, "kind": 4098}]}]}],
                "shared": [], "inputs": [{"kind": 4096}], "outlets": []}],
   "routes": [{"from": 0, "from_kind": 61440, "into": 1, "into_kind": 4096}]}]}
```

A module is named by its C object; an instance names the module it runs, and `shared` holds the system-scope instances. A kind
is `scope * 4096 + index`: scope 0 is `rt`, 1 to 5 the subsystems (by the scope of each subsystem's catalog), 14 a slot of the
module and 15 the system's foreign catalog. `foreign` may be null. Routes name systems by their index. A finding of the scan
(`rule`, `object` and a `detail` text) is reported as `wiring-unreadable` with `form` and `detail` (the object), and the
document's applications are not judged.

## The model
For each system, the judge resolves each slot of each instance: its first bind, else the slot's entry in the instance's
subsystem catalog, else in the foreign catalog. A null slot without a bind is open; an emit row on it is inert. A handler or a
fold row of a slot gets one reference per kind of the slot (the resolved one and each further bind), an emit row the resolved
one only. Every kind must have an entry in its system, and the routes' ends must be two different systems of the application.
Anything the judge cannot resolve makes the application `wiring-unreadable`, with `form`:

| Form | When |
|---|---|
| `catalog-missing`, `catalog-faulty` | a named catalog (or `rt`) has no scan, or its scan has findings |
| `catalog-scope`, `scope-taken` | a subsystem catalog's scope is not 1 to 5, or two subsystems of a system share one; a foreign catalog's is not 15 |
| `module-missing` | an instance names no module of the document |
| `slot-unresolved`, `slot-unknown`, `open-slot`, `bind-past-slots` | a named slot found in no catalog; a slot kind past the module's slots; a handler or fold row on an open slot; a bind past the slots |
| `kind-unknown` | a kind of a row, bind, input or outlet, or a route's end, with no entry in its system |
| `route-ends` | a route whose ends are not two systems of the application |
| `emit-most` | an emit row whose `most` is not 1 to 65,535, as the generator takes it |
| any rule of the scan | a declaration the scan could not read |

The judge does not repeat the product's structural rules (names, limits, `least`, the entry of each row, read sizes). It follows
kinds, as the runtime does.

## Findings
All are errors. The last column says which rules G5d lets a baseline hold.

| Rule | When | Baseline |
|---|---|---|
| `internal-event-crosses-subsystem` | an instance of a subsystem handles, emits or folds an internal kind of another subsystem; a system-scope instance does so with any internal kind; a route names an internal kind at either end | yes |
| `cross-system-without-link` | a system emits a foreign kind that no route carries out of it, or handles or folds a foreign kind that no route delivers into it. A fold of a foreign kind that a route carries out passes: the system folds its own records | yes |
| `read-outside-subsystem` | a read that finds no selector in the reader's subsystem or at system scope (a system-scope reader looks at system scope only); `reason` is `other-subsystem` when another subsystem has the selector, else `no-selector` | yes |
| `event-without-subscriber` | `reason` `emitted` or `input`: a kind that nothing in the system handles, folds, routes out or lists as an outlet; `routed-in`: a route delivers a kind that nothing in the target handles, folds or lists as an outlet (a route out again does not count, because a received record is not routed on); `route-without-source`: a route's kind is neither an input of its source nor emitted there; `foreign-input-without-route`: an input of a foreign kind that no route carries out. An entry whose `use` is `recorded-only` is exempt from the first three | yes |
| `cascade-cycle` | handlers can trigger each other without end; `kind` is the smallest kind on a cycle. The system's budgets are not judged | no |
| `step-budget-exceeded` | a start's bound plus 80 (a refusal record) exceeds `step_bytes`; `start` is `input`, `started` (`rt.started`), `routed` or `refusal`, with `bytes` and `limit` | yes |
| `wiring-unreadable` | above | no |

A kind is named by `kind` (its entry) and `catalog`, never by number, so a catalog that grows at its end moves no finding; a
row by `module`, `subsystem` (null at system scope) and `row` (`handler`, `emit`, `fold` or `route`).

The bound of a kind `k` is `C(k) = rec(k) + sum of most * C(j)` over every handler reference of `k` and each kind `j` it may
emit, with `rec(k) = 48 + round8(fixed_bytes + tail_max_bytes)`, in saturating 64-bit arithmetic. The starts of a system are its
inputs and `rt.started` (`C(k)`), each kind routed into it (`C(k) + 16`, or `+ 24` when the record has no payload: a received
record is 64 bytes, a reference 72), and a refusal routed back (96, or `C(rt.step_refused) + 16` when the system handles
refusals and that is more).

## Tests
`native/events_test` runs every case directory of `native/events_test/cases` (`wiring.json`, `catalogs.json`,
`expected.json`), and `native/tools/test.sh` runs it as `events_cases`. The cases are one synthetic application of two systems
(`green`), and one change of it for each finding and `reason`, each form of `wiring-unreadable`, the exemptions (recorded-only,
outlet, a fold of an own routed kind, a system-scope selector), each start of the budget one byte over its limit (and three of them
exactly at it), and the inputs the judge refuses. Each rule was planted out (a crossing, a link, a reason, the recorded-only exemption, a cycle check
that skips a kind's edge to itself, the `+ 16` and `+ 24` of a routed start, a handled refusal, `most`, the further binds of a
slot) and a case turned red.
