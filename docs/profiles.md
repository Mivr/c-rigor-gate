# Profiles, floors and the technique matrix (T127, P003 section 4 and 10.1)

A module's **profile** says what kind of code it is, and the profile picks the techniques. There are no rigor levels
(#31): no key says how strictly a module is graded. Nobody signs a profile: the gate computes a **floor** from facts it
already has, and a policy may only add. T127 made the pure library (`gate/rigor_lib/profiles.py`) and one judge,
`rigor policy-check` (`gate/rigor_lib/policy_check.py`). Since #34 `rigor grade` decides where each check applies from
the same floors: its gate `applicability` writes one table per grade and the gates that used to read a declared profile
read that table ("The applicability table" below). No product policy has a `profile` key yet.

## The policy key
```toml
[module."//pkg:name"]
profile = ["pure", "parser"]     # a list of names; a single string ("pure") is accepted too
```
Every reader of `policy.toml` accepts the key (`facts_policy` lists it among the allowed keys; the others read only the
keys they know). `policy-check` and the gate `applicability` read it; `fuzz` and `sim` read it only as an
addition to the computed profiles, so a declaration can add checks and never remove one. A
value that is neither a string nor a list of strings, or a list with a duplicate, is exit 2.

## The profiles
`pure` (domain rules, containers, encoders: no IO, no threads), `parser` (reads bytes it did not write), `adapter`
(thin code over a syscall or a third-party library), `concurrent` (shared between threads), `wiring` (composition:
tables, roots, effect dispatch), `ui` (layout and text; computed from a link to the UI toolkit since #34), `safety`
(failure moves hardware; declared only). A module may carry several; it then gets the union of their techniques.

## The technique matrix
`●` gates the verdict, `○` is reported, blank is not run. `profiles.MATRIX` is this table as data and
`profiles.required(profiles)` returns `{technique: "gate" | "report"}`: the union over the profiles, `gate` winning over
`report`. P003 4.1 split some cells by rigor level (`● L3+`, `○ L3+, ● L4`); since #31 every such cell holds the
strictest step it had. Qualifiers the P003 table prints (`if it
parses`, `decoders`, `driver`, `round trip`, `where declared`, `per operation`, the MC/DC threshold) narrow what a
technique is applied to, not whether it runs; they are in `profiles.QUALIFIERS` and `required` ignores them.

| Technique | `pure` | `parser` | `adapter` | `concurrent` | `wiring` | `ui` | `safety` |
|---|---|---|---|---|---|---|---|
| `tests_release_san` | ● | ● | ● | ● | ● | ● | ● |
| `msan` | ● | ● | ○ | ○ |  |  | ● |
| `tsan` |  |  |  | ● | ● |  |  |
| `mutation_zero_survivors` | ● | ● | ○ | ○ |  |  | ● |
| `pseudo_tested_zero` | ● | ● | ● | ● | ● | ● | ● |
| `model_or_property` | ● | ● |  |  |  |  | ● |
| `fuzz` |  | ● | ● |  |  |  | ● |
| `fault_injection_sweep` |  |  | ● |  |  |  | ● |
| `real_os_tests` |  |  | ● | ● |  |  |  |
| `cproof_no_ub` |  | ● |  |  |  |  | ● |
| `cproof_safety_properties` |  |  |  |  |  |  | ● |
| `mcdc` |  |  |  |  |  |  | ● |
| `whole_app_simulation` |  |  |  |  | ● | ● | ● |
| `oracle_trace_replay` |  |  |  |  | ● | ● |  |
| `catalogue_and_layout` |  |  |  |  |  | ● |  |
| `perf_class` | ● | ● | ● |  |  |  | ● |
| `structure_caps` | ○ | ○ | ○ | ○ | ○ | ○ | ● |

The matrix is where a technique applies, not what the gates enforce today: the `mutants` gate holds every mutated
module to zero survivors and the `structure` gate holds every graded module to one table of limits, whatever its
profile says (a `○` cell does not lower either).

## The floors (`profiles.profile_floor`)
`profile_floor(facts, structure=None, prefixes=(), third_labels=())` returns the set of profiles the facts force, or
`{"pure"}` when no rule applies; `floor_reasons` returns, per profile, the `(rule id, symbol or function)` pairs that
triggered it. `safety` is never a floor: it is declared only (no fact says that failure moves hardware yet). A declared
`pure` is never required either: the floor `pure` only means "nothing forces more".

| Rule | Profile | Triggers |
|---|---|---|
| `F-adapter` | `adapter` | an undefined symbol of the syscall and IO table below, an undefined symbol that starts with a reserved prefix of a gate-owned third-party library (`third_party/RESERVED_PREFIXES`), or a dep on such a library (`ALLOWED_LABELS`) |
| `F-concurrent` | `concurrent` | an undefined `pthread_*`, `thrd_*`, `mtx_*`, `cnd_*` symbol; an `__atomic_*`, `__sync_*` or `__c11_atomic_*` identifier in the semantic facts (the builtins, which leave no symbol) |
| `F-parser` | `parser` | an exported function (its name is a defined symbol of the module) with a parameter of type pointer to `char`, `unsigned char`/`uint8_t`, `signed char` or `void`, directly followed by an integer parameter |
| `F-ui` | `ui` | a dep on a gate-owned UI toolkit (`profiles.UI_TOOLKIT_LABELS`: `gate//third_party/lvgl:lvgl`), or an undefined symbol with one of its prefixes (`profiles.UI_TOOLKIT_PREFIXES`: `lv_`, `lvgl_`); #34 |
| `F-wiring` | `wiring` | writable static data (`data`, `bss` or `tls` section, local or external; the `allow_mutable_data` facts of T089); not in tests and fuzzers |

### The syscall and IO table (`profiles.SYSCALL_IO_SYMBOLS`)
Built from the names the product policies' `allow` lists use today (`read`, `write`, `close`, `fsync`, `poll`,
`getaddrinfo`, `send`, `recv`, `mmap`, `nanosleep`, `sysconf`, `getrandom`, `fcntl`, `flock`, `linkat`, ...), minus the
pure libc (`memcpy`, `str*`, `malloc`, `snprintf`, `abort`, `__errno_location`), plus the obvious siblings (the
`open`, `stat`, `socket`, `epoll`, `time`, `stdio` families):

`__fxstat`, `__lxstat`, `__xstat`, `accept`, `accept4`, `bind`, `clock_gettime`, `clock_nanosleep`, `close`, `closedir`, `connect`, `creat`, `dup`, `dup2`, `epoll_create1`, `epoll_ctl`, `epoll_wait`, `fclose`, `fcntl`, `fdatasync`, `fflush`, `fgets`, `flock`, `fopen`, `fprintf`, `fputs`, `fread`, `freeaddrinfo`, `fstat`, `fsync`, `ftruncate`, `fwrite`, `getaddrinfo`, `getenv`, `getpeername`, `getpid`, `getrandom`, `getsockname`, `getsockopt`, `gettimeofday`, `ioctl`, `link`, `linkat`, `listen`, `lseek`, `lstat`, `mkdir`, `mmap`, `mprotect`, `munmap`, `nanosleep`, `open`, `openat`, `opendir`, `perror`, `pipe`, `poll`, `ppoll`, `pread`, `printf`, `pselect`, `putchar`, `puts`, `pwrite`, `read`, `readdir`, `readv`, `recv`, `recvfrom`, `recvmsg`, `rename`, `renameat`, `rmdir`, `select`, `send`, `sendmsg`, `sendto`, `setsockopt`, `shutdown`, `sleep`, `socket`, `stat`, `stderr`, `stdin`, `stdout`, `symlink`, `sysconf`, `time`, `unlink`, `unlinkat`, `usleep`, `write`, `writev`

### Limits, over- and under-reporting
* **F-adapter** reports by name. It over-reports a module that only references `printf` or `stderr` for a debug line,
  and under-reports a syscall not in the table (add it to the table; nothing else changes), a syscall reached through
  a function pointer, `syscall(2)`, or inline asm (the semantic gate bans asm). A call into a dependency's wrapper is
  that dependency's floor, not the caller's.
* **F-concurrent** misses a module that only uses a mutex or atomic type defined in a dependency's header with the
  calls inlined elsewhere; it misses `_Atomic` types used through plain operators (no builtin or symbol appears), and
  it flags a module that merely *references* `pthread_*` (a `system_libs` declaration is not looked at).
* **F-parser** works on the scanner's canonical types, which drop qualifiers and expand typedefs: `const char *` and
  `char *` are the same, `uint8_t *` is `unsigned_char *`, `size_t` is `unsigned_long`. It therefore matches every
  `(char *, int)` pair, a string out-parameter with its capacity included: over-reporting, the safe direction. It
  needs the structure facts: `--structure` is required, and a module with compiled units and no structure facts is
  the error `structure-missing`, so the rule cannot switch itself off. For a function whose type the scanner could
  not read (`null`), or a variadic or unprototyped one, the rule does not apply (under-reporting). It sees a byte buffer only
  when the length is the *next* parameter, only as a single-level pointer (`char **` is not matched), only in
  functions the module defines and exports; a length-first signature `(size_t, const uint8_t *)`, a struct wrapping the
  buffer, and a callback that receives bytes are missed. Functions defined in headers (`static inline`) are not
  exported, so not seen.
* **F-ui** knows one toolkit, LVGL, by its label and its symbol prefixes (a unit test checks both against
  `third_party/ALLOWED_LABELS` and `third_party/RESERVED_PREFIXES`). A module that only includes a wrapper module's header
  and calls the wrapper is that wrapper's floor, not its own; a UI drawn without the vendored toolkit is not seen. The
  same link also makes the module an `adapter` (F-adapter), as for every gate-owned library.
* **F-wiring** counts every writable data object, a `static int counter` in a pure-looking helper included.
  Mutable-data is already an error unless the module's policy has `allow_mutable_data = true` (T089); a module that
  declares it and holds a table is the one `wiring` describes.

## `rigor policy-check`
```
rigor policy-check --policy P.toml --facts DIR --structure DIR [--require-profiles] [--emit-profiles] [--out F]
```
Judges the modules the policy lists that have facts of kind `c_library` or `c_binary`. Exit 0 PASS, 1 FAIL, 2 on any
defect of an input (missing or malformed policy, facts or structure facts), like the other judges.

| Finding | Severity | Fields |
|---|---|---|
| `profile-unknown` | error | `module`, `profile` |
| `profile-missing` | info; error with `--require-profiles` | `module` (no `profile` key, or an empty list) |
| `profile-below-floor` | error | `module`, `profile` (the missing one), `floor_rule`, `symbol` (or `function` for `F-parser`) |
| `level-key-obsolete` | error | `module`, `value`: a table that still carries the obsolete `level` key (#31) |
| `structure-missing` | error | `module`: a judged module whose facts have at least one compiled unit and which has no structure facts (a header-only module is exempt) |
| `facts-missing` | error | `module`: a `[module]` table with no facts in `--facts` |
| `profile-floor` | info | `module`, `floor`, `declared` (one per judged module) |

A module without a profile is not checked against the profile floors (that is what `--require-profiles` is for); one
with an unknown name is not either, its `profile-unknown` is the finding. There is no level floor any more (#31): with no
levels, nothing can sit below the level of a module that depends on it.

`--emit-profiles` prints, sorted by label, a `[module."label"]` table with a `profile = [...]` line per judged module:
the floor, `["pure"]` when none applies. The `[module]` header is part of the output so it is valid TOML; merge each
line into the module's existing table (the table cannot be declared twice). The summary goes to stderr then, so stdout
is only the policy text. This is how product policies get migrated.

Tests: `gate/tests/test_profiles.py` (matrix cell by cell, the union rule, every floor rule with a
positive and a negative case), `gate/tests/test_obsolete_level.py` (no source names a level), `gate/tests/test_profiles_check.py` (findings, the policy key in every
reader, exit codes), and `selftest/profiles.sh` on `selftest/profiles_product/` (facts built on the RE farm; every case
runs twice with byte-identical results).

## The applicability table (#34)
`rigor grade` runs the gate `applicability` right after `mode-divergence` (so after `symbols` and `structure`, whose
facts it reads, and before every gate that reads it). It builds nothing. For every graded module (a product-cell target
of kind `c_library`, `c_binary` or `c_sim`, whether or not the policy lists it; tests, fuzzers, gate-owned and
third-party targets have no row) it writes one row of `<work>/applicability.json`:

```json
{"schema": "applicability/1", "modules": {"//parse:parse": {
  "kind": "c_library",
  "facts": [["parser", "F-parser", "parse_run"]],
  "declared": ["pure"],
  "profiles": ["parser", "pure"],
  "techniques": ["cproof_no_ub", "fuzz", "model_or_property", "msan", "mutation_zero_survivors", "perf_class",
                 "pseudo_tested_zero", "structure_caps", "tests_release_san"]}}}
```

* `facts`: every `[profile, floor rule, symbol or function]` that `floor_reasons` found; `declared`: the policy's
  `profile` names; `profiles`: their union, with `pure` when no rule applies. The union holds every forced profile
  whatever is declared, so a declaration can only add.
* `techniques`: the techniques of the matrix with a cell for one of the profiles, gated or reported. The two cells whose qualifier is itself a fact
  count only with that fact (`applicability.CONDITIONAL`): `fuzz` for `adapter` ("if it parses") and for `safety`
  ("decoders") need `parser`. So `fuzz` is in a row exactly when the F-parser fact holds or `parser` is declared.

Findings of the gate:

| Finding | Severity | Fields |
|---|---|---|
| `profile-below-floor` | error | `module`, `profile` (forced and not declared), `floor_rule`, `symbol` (or `function` for F-parser): a declaration that contradicts the facts. A module without a `profile` key declares nothing and is never this finding |
| `profile-unknown` | error | `module`, `profile` |
| `structure-missing` | error | `module`: a module with product sources (one `structure` builds facts for) without structure facts, so F-parser could not be decided for it. A module whose only unit is generated by a gate rule (`c_catalog`, `c_embed`) has no product source and no structure facts by design: F-parser is not applied to that generated code |
| `level-key-obsolete` | error | `module`, `value`: a policy table that still carries the obsolete `level` key, whatever its value (#31); the `symbols` gate reports the same table as `policy-level-key` |
| `applies` | info | `module` and the whole row: one per row |
| `applicability-table` | info | `sha256` of the table file, `modules` |

The verdict's core holds each gate's `findings_sha256`, so the `applies` rows and the file's sha256 bind the table into
`core`: any changed row changes `core_sha256`. NOT_RUN unless `structure` produced a result (PASS or FAIL: a structure
finding does not stop it) and the facts were built; then the gates that need the table are NOT_RUN too. `--only` with
`fuzz`, `sim`, `mutants` or a witness gate also runs `structure` and `applicability`.

The readers, and what each takes from the table:

| Gate | Reads | Before #34 |
|---|---|---|
| `fuzz` | every row whose `techniques` hold `fuzz` must be fuzzed (`fuzz-missing`), with the default budget unless the policy sets `fuzz_runs`; the policy's `fuzz = true` and a declared `parser` still add (`fuzz_gate.load_policy`) | only `fuzz = true` and a declared `parser` |
| `sim` | every row whose `profiles` meet `[sim] profiles` must be in a `c_sim`'s link closure (`sim-module-unreached`); a declared profile still adds (`sim_policy.profile_modules`) | only declared profiles |

`rigor fuzz` and `rigor sim` take the table as `--applicability T.json`; without it (a caller that builds the inputs by
hand) only the policy's additions count. `rigor grade` always passes the one its gate wrote.

Canaries: `fuzz-missing-declared-pure` (a `(const uint8_t *, size_t)` export, no harness, declared `pure`: `fuzz`
fuzz-missing and `applicability` profile-below-floor), `ui-profile-dropped` (a module linking LVGL with no `profile`
key and `[sim] profiles = ["ui"]`: `sim` sim-module-unreached) and the green control `applicability-pure-green` (a pure
module declared `pure`: its row holds only the pure techniques and the grade passes). Tests: `gate/tests/test_applicability.py`,
the F-ui cases of `gate/tests/test_profiles.py`, `gate/tests/test_grade_tier.py`, `gate/tests/test_grade_fuzz.py`.

What it still does not show. Facts are only as good as the extractors: a capability reached through an uninstrumented
library (threads created inside a vendored library, IO behind a function pointer) needs its own fact, and so does an
actuator port: no extractor finds one yet, so `safety` stays declared only (and therefore can only add). Every exported
`(byte pointer, integer)` function is a parser by F-parser, an output buffer with its capacity included
(over-reporting, the safe direction): such a module must now be fuzzed even when its policy declares otherwise.
