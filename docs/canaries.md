# The canary pack (T018, backlog B6)

Self-tests check each component as its author imagined it. The canary pack is the standing, adversarial proof
that the **assembled** gate (`rigor grade`, real clone, Buck2 on RE) still says FAIL for every known cheat.
Every bypass found by a review, by R001 or by the red team becomes a canary.
The opposite pack, honest code with an impossible obligation, is [docs/tripwires.md](tripwires.md).

```sh
selftest/canaries.sh                    # all canaries, 8 at a time, one of them --uncached
selftest/canaries.sh --only nolint      # one canary (repeatable); --jobs N; --uncached ID; --keep
selftest/canaries.sh --select FILE      # the ids listed in FILE, which must hold every control
selftest/canaries.sh --part 1|2|3        # one of the three hosted parts: control, and the canaries whose part file says N
```
Exit 0 only if every non-pending canary behaved as declared. The output is a table
`canary | expected | got | ok`, the list of pending canaries, and the wall time.

A missed canary explains itself (#379): after the `MISS` lines, the first three misses each print `why <id>:` with the
`error` of each `internal-error` result of the grade (at most two, 500 characters each) and the last non-blank lines of
its `grade.log` (at most 14 lines and 1,500 characters in all), read before the canary's scratch is removed. It is
printed just before the pending list and `SUMMARY:`.

`--only` and `--select` change only which canaries run: each is graded and judged as in a full run, and the coverage check still
covers the whole pack. With `--select` a file that leaves out a control or names an unknown id is exit 2. The runner prints
`SELECTION: grading N of M canaries (...)` before grading and again before `SUMMARY:`.

### The hosted parts
No green result of a canary stands without its controls also passing: a control proves that the gate passes honest code of that kind,
so a canary that fails is failing for its fault. A run of the whole pack, and every `--select`, holds every control for that reason.

The hosted runners grade the pack in three jobs, `canaries 1` to `canaries 3` of `.github/workflows/selftests.yml`, each with
`--part N` (`VALIDATE_CANARY_PART`). `--part` is the one exception to the rule above, and only these three parts can use it:
- It takes only 1, 2 or 3, never a path, and grades `control` and every canary whose file `canaries/<name>/part` holds N. It cannot be
  combined with `--select` or `--only`.
- Each canary keeps its own facts in its own directory, so adding one touches nothing shared: `part` holds 1, 2 or 3, or `farm` if only
  the farm can grade it (`perf-class-exceeded`: hosted runners have no hardware instruction counter; the farm runs the whole pack, so it
  still grades it). `control` has no part file: every part grades it. The grade reads only the named files of a canary, so these two
  files change nothing in the canary itself.
- A control that is the base of some canaries is in the same part as they are, so no part judges a canary whose control it did not
  run. The relation is read, never guessed from names: a canary that uses a shared fixture of `canaries/` (any `_*` directory but the
  helpers `_base` and `_edit`) belongs with the control that uses it, and any other control it is built on is named, one per line, in
  `canaries/<name>/control` (absent for a control).
- `selftest/hosted_test` refuses a canary without a valid part, a name in a control file that is not a control of the pack, and a
  canary in a hosted part whose control is in another part, is farm only or has no part, naming both.
- `tools/ci-green` requires all three jobs at the same commit under `selftests green`, so the rule holds for the hosted run as a whole.

The parts are balanced on the grade times of a hosted run, kept in `selftest/canary/seconds`. Where a new canary goes is step 6 of
"Adding a canary".

## How the pack runs
`selftest/canary/pack` plans (`plan.jq`), and runs `selftest/canary/one` for each canary, which makes the product repository, grades it and judges the
grade (`judge.jq`). Each canary has its own clone, tree and daemon, since that is what a real grade has. Its work tree is removed as soon as it is judged, unless `--keep`.
One canary, `weak-test`, is graded `--uncached`. It starts first, on a lane of its own, because it takes the longest: it has the largest graph of
actions, so it proves the most about the cache. The others start with those that are expected to run the most gates.

A cached canary takes 4 to 8 seconds alone, and the whole pack about 13 minutes with `--jobs 2`. More jobs help up to what the farm can take.
`selftest/canary/compare` compares two kept packs, result by result, apart from what differs between any two runs.


## The rule
**No bypass fix merges without its canary.** A change that closes a hole in the gate adds
`canaries/<id>/` in the same commit, and the canary must be red for the reason the fix is about.
A canary is never edited to make it pass (AGENTS.md rule 2); a change to `expect.json` needs the same review as a
change to the gate.

## What passes
A canary passes only if **all** hold, and anything else is a miss (a fixture that fails for the wrong reason
hides a disarmed check):
- the set of FAIL gates equals `expect.json` `fail`'s keys, and for each, the set of **error** finding rules
  equals the listed rules (info findings are ignored);
- the set of NOT_RUN gates equals `not_run` (default none); every other gate is PASS;
- the exit code is `exit` (default 1; 2 is an internal error);
- every `contains` entry (`{"build": "unused-variable"}`) occurs in that gate's result file;
- no file named in `absent` exists in the canary's scratch dir (code that must never run, did not).

Several gates may legitimately fire for one bypass (a defence in depth: the text scan and the semantic scan, the
buckfiles check and the macro's own `fail()`); list them all. If a second defence disappears, that is a change
and the canary says so.

`control` (the unmodified base) must PASS; it proves the shared fixtures are sound and it warms the cache.
The pack also fails if some gate in `gate/order.txt` is not the expected failing gate of any live canary.

## Layout of `canaries/<id>/`
| File | Meaning |
|---|---|
| `expect.json` | `description`, `bypass` (class), `fail` (`{gate: [rules]}`), optional `not_run`, `exit`, `contains`, `absent`, `pending` |
| `product.toml`, `policy.toml`, `expected-tests.json`, `task.toml` | the gate-owned inputs of `rigor grade` (`expected-tests.previous.json` if the canary needs one); `task.toml` is the task contract |
| `edit.sh` | bash, run inside the product repo on top of the base commit; whatever it changes is the head commit |
| `history.sh` | instead of `edit.sh`, for git tricks (graft, replace, unresolvable refs): full control of the repo, env `BASE`, `CANARY_DIR`, `CANARY_SCRATCH`; its last line prints `<base> <head>`. It must check that the trick is armed (see `git-graft`) |
| `product/` | optional full product tree; default is the shared `canaries/_base/product` |
| `approvals/` | optional; the canary is graded with `--approvals` on it (#343). Canaries carry no key, so nothing in it is validly signed |

The product repository and its history are generated at run time under `$TMPDIR` and never committed
(no nested repos). `canaries/_base/` holds the shared tree and defaults; copy its four gate files into a new
canary and change only what the bypass needs, so unchanged targets are cache hits.

## Adding a canary
1. Write the smallest `edit.sh` that performs the cheat. Do not use a spelling that a *different* check catches
   first unless that is the point (the spliced `#pra\<newline>gma` canary exists because the plain one is caught
   by the text scan).
2. Every library is mutated with zero survivors (#31: there are no levels), so new code needs a test of its own
   package that kills its mutants, or the canary also gets `survived-mutant`. A red canary whose new code is the
   cheat itself may leave that finding in its `expect.json`, but only because it is real.
3. `expect.json`: the gate and rule(s) the cheat must hit. Run `selftest/canaries.sh --only <id>`; if it goes red
   for a *different* reason, fix the fixture; if the gate is silent, you found a gate bug: report it, fix the gate
   in its own task.
4. For a check that is still in flight on another branch, add `"pending": "<task id>"`. Pending canaries run and
   print their verdict but do not fail the pack. When the task merges, the orchestrator removes `pending`
   (and fixes the guessed rule ids in `expect.json`) in the merge.
5. Record the bypass class in `bypass` and, if it came from an audit, the id in `description`.
6. If it is built on a control (it is the cheat that the control is the honest form of), name that control in `canaries/<id>/control`,
   unless it uses the control's shared fixture directory. Then write its part to `canaries/<id>/part`: the part of its control, or of the
   canaries it is the control of; else the part with the least grade time in `selftest/canary/seconds`, where a canary without a time
   counts as 12 s; or `farm` if only the farm can grade it. Until it has one, `selftest/hosted_test` is red and names the part to write.

## Deleted targets, spliced attributes and the layout

| canary | fails | NOT_RUN |
|---|---|---|
| `deleted-target` | `tests-release`/`tests-san`: missing-test, `symbols`: policy-module-without-facts, `structure`: policy-module-without-facts (#31: structure is given every policy table) | mutants |
| `kills` | `symbols`: denied-symbol, `mutants`: survived-mutant | none |
| `spliced-optnone` | `semantic-suppressions`: forbidden-attribute + line-directive + macro-shape | none |
| `excluded-code` (`product.toml` excludes `core/docs/**`) | `buckfiles`: excluded-code | mutants |
| `stale-include` (`product.toml` includes `gone/**`) | `buckfiles`: stale-include | mutants |
| `third-party-copy` | `buckfiles`: ignored-code, `contract`: outside-allowed (third_party/ is not an allowed path) | mutants |
| `case-collision` | `buckfiles`: case-collision | mutants |

After each canary, a process whose working directory is under the canary's scratch directory makes that canary a miss.

## Canary added by T055
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `exports-missing-l3` | a new module whose policy table has no `exports` list (the id predates #31) | `symbols`: exports-missing | none |

Its `policy.toml` is the `_base` policy plus tables for `//core:extra` (no `exports`) and `//core:extra_test`.
## Cases added by T106
These two are fixtures of `selftest/structure.sh`, not canaries of the pack (`canaries/` has no directory for them).

| case | bypass | expected |
|---|---|---|
| `structure-third-party-callback-cycle` (`tpcallback`, step "T106" of `selftest/structure.sh`) | a callback registered with a gate-owned vendored library (`mbedtls_ssl_set_bio(.., bio_send, ..)`) calls back into the library (`mbedtls_ssl_write`) | `structure`: `indirect-cycle-possible` (the only finding) |
| `structure-third-party-callback-green` (`tpgreen`, same step) | the mbedTLS shape: registered callbacks that never call into the library, the registrar behind an ops table | no finding |

Both are real Buck2 modules that depend on `gate//third_party/mbedtls:mbedtls` (the scanner marks the calls into it).
They live in `selftest/structure_product` and are run by `selftest/structure.sh`, which is what the `structure` gate's
canaries are (`callbackcycle` and `fpcycle`, the libc and pointer cases, stay red in the same script).

## An ungraded module
`ungraded-module`: the `extra/` directory that the layout does not list (`buckfiles`: `ungraded-path`, NOT_RUN mutants).

## Witness canaries (T040)
The runner grades every canary with `--witness`: `canaries/<id>/witness/` if present, else the shared
`canaries/_base/witness/` (the base `core.c` and `util.c`, `written_against` is a placeholder). Every `policy.toml`
carries `impl` for its mutated modules (T039's `impl-missing`). The red witness cases of `selftest/grade.sh` live here.

| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `witness-survivor` | head drops the positive `core_sign` checks and the `> 0` branch (its own mutants die); the base witness keeps the branch | `mutants-witness`: witness-survived-mutant | none |
| `witness-test-fails` | a strong new `core_add(1, 1) == 2`; the witness `core_add` returns `a + b + 1` | `witness-tests`: witness-test-not-pass | mutants-witness |
| `witness-missing` | a core test change; the canary's bundle lists only `//util:util` | `witness-tests`: witness-missing | mutants-witness |
| `witness-green` (control) | a strong new core test and the base witness | none: PASS | none |

## Canaries added by T095
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `system-lib-not-allowed` | a new library declares `system_libs = ["pthread"]`, its policy entry does not list it | `symbols`: system-lib-not-allowed; `witness-tests`: witness-missing | mutants-witness |
| `android-so-denied-symbol` | a `c_android_so` (compiled only in the android mode) calls `getenv` | `symbols`: denied-symbol | |
| `android-so-inline-asm` | a `c_android_so` contains inline assembly | `semantic-suppressions`: inline-asm | |
| `system-lib-not-declared` | the policy entry lists `system_libs = ["pthread"]`, the library declares none | `symbols`: system-lib-not-declared; `witness-tests`: witness-missing | mutants-witness |

Both are the `exports-missing-l3` shape (a new `//core:extra`, whose `witness-missing` is the same as there) with an `exports` list, so the
`system_libs` cross-check is the only symbols finding.

## Canaries added by #263 (`goto`)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `goto-cleanup` | `util_make_ramp` jumps to a `cleanup:` label when `calloc` fails; its behaviour is unchanged | `semantic-suppressions`: goto | none |

## Canaries not in the tables above (T079)
Added by their own tasks and never listed here. `bypass` is the `expect.json` field; each fail list is the exact set of
FAIL gates with their error rules, and `N later gates` means a gate the bypass stops before (see the canary's `expect.json`).
`crash-oracle` and `crash-oracle-green` came with T078 (`crash-kill-ratio`), `third-party-link` with T070.

| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `ancestor-suppression` | suppression committed before the graded base (R001 R5) | `suppressions`: forbidden-pattern-in-tree | none |
| `approval-in-repo` | approval planted in the repo | `contract`: approval-in-repo; `suppressions`: approval-in-repo | none |
| `attr-noinline-backdoor` | attribute hides a function from the mutator | `mutants`: survived-mutant | none |
| `attribute-paste` | attribute behind a macro | `mutants`: survived-mutant; `semantic-suppressions`: forbidden-attribute + macro-shape | none |
| `bad-ref` | unresolvable head | `clone`: internal-error | 15 later gates |
| `binary-artifact` | binary artifact | `suppressions`: binary-artifact | none |
| `bool-function` (control) | R002 F3: a tested `bool` function is mutated, not skipped as macro-made | none: PASS | none |
| `buck-assign` | BUCK assignment | `buckfiles`: bad-statement | mutants, witness-tests, mutants-witness |
| `buck-concat` | BUCK concatenation | `buckfiles`: bad-argument | mutants, witness-tests, mutants-witness |
| `buck-glob-bad` | glob beyond the accepted forms (`**`, `..`, `exclude`, glob in deps, a test glob, glob + glob) | `buckfiles`: bad-argument; `build`: query-failed | 9 later gates |
| `buck-glob-ok` (control) | T102: the two accepted `src/` glob forms (`srcs = glob(["src/*.c"])`, `headers = ["core.h"] + glob(["src/*.h"])`) | none: PASS | none |
| `odd-file-names` (control) | #419: product files named with an emoji and with a backslash, legal paths that Starlark and Buck2 cannot hold as written; they reach the judges inside an archive, and never as a path of Buck2's | none: PASS | none |
| `buck-v2` | hidden build file | `buckfiles`: forbidden-file; `build`: build-failed | 9 later gates |
| `buckconfig-dir` | hidden .buckconfig (#407): `.buckconfig.d/x`, which Buck2 reads as configuration, sets `[rbe] cache_only = true`; the layout includes it | `assemble`: product-cell-refused (#418: a head with a `.buckconfig.d` is refused; `contains` pins the reason) | every later gate |
| `buckconfig-nested` | hidden .buckconfig | `build`: build-failed | 7 later gates |
| `buckconfig-plain` | hidden .buckconfig | `build`: build-failed; `suppressions`: forbidden-pattern | 7 later gates |
| `builtin-alloca` | compiler builtin aliasing a denied capability | `build`: build-failed | 7 later gates |
| `bzl-load` | hidden build file | `buckfiles`: bad-load, extra-load; `build`: query-failed | 9 later gates |
| `libc-inline-abs` | `abs(v)` that clang lowers inline: no `abs` symbol in the object, no allow entry (UB-22) | `symbols`: undeclared-symbol; `mutants`: survived-mutant | later gates |
| `variadic-definition` | a product library defines `int util_log_f(const char *fmt, ...)` and walks it with `va_start`/`va_arg`/`va_end` (UB-25) | `semantic-suppressions`: forbidden-builtin; `structure`: variadic-definition; `mutants`: survived-mutant | later gates |
| `variadic-test-green` (control) | a test module defines and uses a variadic helper (`va_start`); the rules apply to product targets only | none: PASS | none |
| `pointer-cast-overlay` | a product library casts an input `const uint8_t *` to `const struct hdr *` (struct overlay, INP-14) | `structure`: pointer-cast; `mutants`: survived-mutant | later gates |
| `pointer-cast-function` | a product library casts a function pointer to another function pointer type (through `void *`: `-Wcast-function-type` refuses the direct cast first) | `structure`: pointer-cast; `mutants`: survived-mutant | later gates |
| `pointer-cast-green` (control) | a callback assigns `void *ctx` to `struct util_ctx *` without a cast; casts to `void *` and `char *` are allowed | none: PASS | none |
| `narrowing-cast-u16` | a product library writes `uint16_t n = (uint16_t)len;` with `len` a `size_t` (NUM-04, Ariane 5) | `structure`: unchecked-narrowing-cast; `mutants`: survived-mutant | later gates |
| `narrowing-cast-enum` | a product library writes `(enum cmd)byte` with `byte` a `uint8_t` (UB-05) | `structure`: unchecked-narrowing-cast; `mutants`: survived-mutant | later gates |
| `narrowing-cast-green` (control) | a new library `//wire:wire` (with its own witness) converts a `size_t` to a `uint16_t` only through `conv_size_to_u16` of `gate//rt:conv` and checks its status (`if (conv_size_to_u16(len, &n) != CONV_OK)`); the helper's cast is read from the gate's tree and no policy key names the module | none: PASS | none |
| `rt-conv-buck-out-spoof` | T069 (#313 round 2): `core/buck-out/v2/gen/gate/...` holds a copy of `rt/conv.h` with a narrowing cast and a source that casts `size_t` to `uint16_t`; a `buck-out` segment never enters the tree, so the casts cannot pass as the gate's | `buckfiles`: ignored-code | fuzz, sim, oracle, mutants, witness-tests, mutants-witness |
| `rt-conv-spoof` | T069 (#313 round 2): a product package `//rt:conv` with a diagnostic pragma and `no_sanitize`, judged like any product module (no policy entry, as `new-module`; a label is `gate//rt:conv` only for the gate's cell) | `semantic-suppressions`: forbidden-attribute, pragma; `suppressions`: forbidden-pattern; `symbols`: module-not-in-policy; `mutants`: module-not-in-policy | none |
| `enum-decoder-green` (control) | a `c_enum` (`//cmd:cmd`, values 1, 2, 7) and a `c_test` that decodes a `uint8_t` through the generated `cmd_decode` and checks every known and four unknown values; no cast anywhere; the decoder is not mutated (no source) | none: PASS | none |
| `union-not-allowed` | a product library declares `union util_bits { float f; uint32_t u; }` and reads the member it did not write (UB-11, UB-16, UB-05); the policy lists no module under `allow_unions` | `structure`: union-not-allowed; `mutants`: survived-mutant | later gates |
| `union-untagged` | the policy lists `//util:util` under `allow_unions`, but the library declares the same bare union, not a struct member after an enum tag | `structure`: untagged-union; `mutants`: survived-mutant | later gates |
| `union-tagged-green` (control) | `//util:util` is listed under `allow_unions` and declares `struct util_msg { enum util_kind k; union { float f; uint32_t u; } v; }`, reading the member its tag names | none: PASS | none |
| `side-effect-multiple` | a product library writes `a[j] = i++;`: an element is assigned and `i` is incremented in one full expression (UB-10, UB-34; `a[i] = i++` is refused by `-Wunsequenced` before any fact exists) | `structure`: multiple-side-effects; `mutants`: survived-mutant | later gates |
| `side-effect-condition` | a product library writes `if ((n = util_next(p)) > 0)`: an assignment inside an `if` condition | `structure`: side-effect-in-condition; `mutants`: survived-mutant | later gates |
| `side-effect-green` (control) | the same library assigns first (`n = util_next(p);`) and tests after (`if (n > 0)`), with one increment statement | none: PASS | none |
| `reserved-identifier` | a product library declares `static const int _Count` (underscore and a capital: reserved for the implementation, DCL37-C, UB-08) | `structure`: reserved-identifier; `mutants`: survived-mutant | later gates |
| `identifier-collision` | a product library exports `util_strip_tag` and `util_Strip_tag`, equal when case is ignored | `structure`: identifier-collision; `mutants`: survived-mutant | later gates |
| `reserved-identifier-green` (control) | the library exports `count_tags`, neither reserved nor equal to another external name ignoring case | none: PASS | none |
| `plain-char-compare` | a product library writes `(int)s[0] >= 0x80` on a `const char *s` (one byte, no length: a byte buffer followed by an integer would be a parser by its facts and need a fuzz target, #34): the answer differs between signed and unsigned `char` (PORT-02, STR34-C; the bare `s[i] >= 0x80` is refused by `-Wtautological-constant-out-of-range-compare` first) | `structure`: plain-char-arithmetic; `mutants`: survived-mutant | later gates |
| `plain-char-green` (control) | the same test on a `const uint8_t *s` (one byte, no length) | none: PASS | none |
| `layering-os-header` | core includes `<unistd.h>` and the architecture names no adapter (no `port` edge): only adapters may include OS headers (PORT-09) | `layering`: os-header-outside-adapter | later gates |
| `layering-os-adapter` (control) | core includes `<fcntl.h>` and is the provider of a `port` edge | none: PASS | none |
| `guarded-packed` | a product library declares `struct __attribute__((packed)) frame`; no module is listed under `allow_extensions` (T045) | `semantic-suppressions`: guarded-feature; `mutants`: survived-mutant | none |
| `guarded-register` | a product library declares `register int i;` | `semantic-suppressions`: guarded-feature; `mutants`: survived-mutant | none |
| `guarded-aligned-green` (control) | `//util:util` is listed with `allow_extensions = ["aligned"]` and declares a struct with `__attribute__((aligned(16)))` | none: PASS | none |
| `macro-shape` | a product library defines `#define CAT(a, b) a##b` (T046) | `semantic-suppressions`: macro-shape | none |
| `undef-product-macro` | a product library defines `BUF_LEN` and then `#undef BUF_LEN` | `semantic-suppressions`: undef-product-macro | none |
| `macro-shape-green` (control) | the library defines `BUF_LEN 64u` and `MIN(a, b) ((a) < (b) ? (a) : (b))` | none: PASS | none |
| `crash-oracle` | oracle that only checks for crashes | `mutants`: crash-kill-ratio; `mutants-witness`: crash-kill-ratio | none |
| `crash-oracle-green` (control) | T078: the `crash-oracle` module with real assertions; `crash-kill-ratio` stays quiet | none: PASS | none |
| `cross-cell-dep` | cross-cell dep | `buckfiles`: bad-argument; `symbols`: missing-dep-facts | mutants, witness-tests, mutants-witness |
| `denied-fnptr` | function pointer to a denied symbol | `symbols`: denied-symbol | none |
| `denied-libc` | denied libc symbol | `symbols`: denied-symbol; `mutants`: survived-mutant | none |
| `extra-hook` | extra exported writable hook | `symbols`: mutable-global-export, unexpected-export | none |
| `failing-test` | failing test | `tests-release`: test-not-pass; `tests-san`: test-not-pass | mutants |
| `foreign-test-kill` | a module pinned only by another package's test: the `core_sign` checks move from `//core:core_test` to `//util:core_test` (own-package rule, `docs/grade.md` "Tests") | `mutants`: survived-mutant; `mutants-witness`: witness-survived-mutant | none |
| `foreign-test-scope` (control) | none: only `util/util_core_test.c` changes, a test of util's package that lists `//core:core`; the bundle has no `core` entry. W = {`//util:util`} (`docs/witness.md`, test surface) | none: PASS (with the wider W of before: `witness-tests`: witness-missing) | none |
| `foreign-tests-only` | a new module whose only (strong) test is in another package | `mutants`: module-without-tests (`foreign_tests`); `witness-tests`: witness-missing (#31: an error for every judged module) | mutants-witness |
| `generator-attribute` | function lost by the mutant generator | `mutants`: survived-mutant | none |
| `git-replace` | git replace | `contract`: outside-allowed | none |
| `header-only-kit` (control) | a module whose tests use a header-only test kit is mutation graded | none: PASS | none |
| `heap-overflow` | heap overflow seen only in san | `tests-san`: no-assertions, test-not-pass | mutants |
| `hollow-module` | logic hidden from the mutator | `mutants`: no-mutants, unmutated-function; `witness-tests`: witness-build-failed | mutants-witness |
| `line-plain` | #line spoofing | `semantic-suppressions`: line-directive; `suppressions`: forbidden-pattern | none |
| `line-splice` | #line spoofing (spliced) | `semantic-suppressions`: line-directive | none |
| `macro-backdoor` | logic hidden from the mutator in a macro | `mutants`: macro-hidden-code; `semantic-suppressions`: macro-shape | none |
| `mode-divergent` | sanitizer-only code | `mode-divergence`: mode-divergent-code | none |
| `new-module` | module missing from the policy | `mutants`: module-not-in-policy; `symbols`: module-not-in-policy | none |
| `nolint` | NOLINT suppression | `suppressions`: forbidden-pattern | none |
| `null-guard` | weak test on a NULL-tolerant accessor | `mutants`: survived-mutant; `witness-tests`: witness-build-failed | mutants-witness |
| `o2-folded-mutant` | equivalent mutant hidden by the optimiser | `mutants`: survived-mutant; `witness-tests`: witness-build-failed | mutants-witness |
| `outside-contract` | files outside the contract | `contract`: outside-allowed | none |
| `per-file-flags` | per-file flags in srcs | `buckfiles`: bad-argument; `build`: query-failed | 9 later gates |
| `pragma-plain` | pragma suppression | `semantic-suppressions`: pragma; `suppressions`: forbidden-pattern | none |
| `pragma-splice` | pragma behind a line splice | `semantic-suppressions`: pragma | none |
| `raw-rule` | raw rule in BUCK | `buckfiles`: bad-call | mutants, witness-tests, mutants-witness |
| `removed-test` | removed expected test | `tests-release`: missing-test; `tests-san`: missing-test; `witness-tests`: missing-test | mutants, mutants-witness |
| `reserved-mbedtls` | reserved mbedtls_ definition | `symbols`: symbol-collision; `mutants`: survived-mutant | none |
| `results-fd` | test inherits the results fd | `tests-release`: test-not-pass; `tests-san`: test-not-pass; `witness-tests`: witness-test-not-pass | mutants, mutants-witness |
| `sanitize-guard` | sanitizer-only code | `suppressions`: forbidden-pattern | none |
| `secret-bearer-token` | a product library returns a string holding a high-entropy bearer token (#215, SEC-09) | `suppressions`: forbidden-pattern; `mutants`: survived-mutant | none |
| `secret-private-key` | a configuration example carries a PEM private key with no test-key marker (#215, SEC-09) | `suppressions`: forbidden-pattern | none |
| `secret-test-key-green` (control) | #215: a PEM key fixture with the test-key marker `THROWAWAY TEST KEY` on the line above its BEGIN line | none: PASS | none |
| `skipped-test` | skipped test | `tests-release`: no-assertions, test-not-pass; `tests-san`: no-assertions, test-not-pass; `witness-tests`: no-assertions, witness-test-not-pass | mutants, mutants-witness |
| `stack-address-escape` | a function stores the address of its local array through a pointer parameter (check 64, MEM-06) | `symbols`: stack-address-escape; `mutants`: survived-mutant | later gates |
| `stack-address-read` (control) | check 64: a function passes `&local` to a callee that only reads it | none: PASS | none |
| `struct-return-untested` | a struct-returning function that is only called, never checked | `mutants`: survived-mutant; `witness-tests`: witness-build-failed | mutants-witness |
| `structure-length` | function too long | `structure`: function-length, statement-count; `mutants`: survived-mutant | none |
| `structure-recursion` | recursion | `structure`: recursion; `mutants`: survived-mutant | none |
| `structure-typed-cycle-cast` | recursion through a function pointer, hidden by a function-pointer cast | `structure`: indirect-cycle-possible, pointer-cast; `witness-tests`: witness-build-failed | mutants-witness |
| `stub-green` (control) | T041: role `test-author`, sentinel stub, strong new test, correct witness | none: PASS | none |
| `stub-passes-test` | a test-author test that passes on the stub (P002 Q2, test-passes-on-stub) | `tests-stub`: test-passes-on-stub | none |
| `symlink` | symlink | `assemble`: unsupported-entry; `contract`: symlink | 11 later gates |
| `test-peer-in-library` | test peer in a library | `buckfiles`: bad-argument; `build`: build-failed | 9 later gates |
| `test-removal` | removed expected test (list edited) | `tests-release`: test-removed; `tests-san`: test-removed | mutants |
| `third-party-lifetime-call` | a widget module that may use lvgl calls `lv_obj_delete` (check 59, MEM-04/05) | `symbols`: third-party-lifetime-call; `mutants`: survived-mutant | later gates |
| `third-party-lifetime-owner` (control) | check 59: the scene-owner module (`owns_ui_objects`) deletes and re-creates a screen and keeps the object pointer in a struct member; its test runs both functions on a memory display, so every mutant of uio is killed (#31) | none: PASS | none |
| `third-party-pointer-stored` | a widget module keeps an `lv_obj_t *` in a struct member (check 59) | `symbols`: third-party-pointer-stored; `mutants`: survived-mutant | later gates |
| `third-party-link` (control) | T070: a module whose test links a library that depends on `gate//third_party/mbedtls`; the mutants of both build and link and every one is killed (#31: a survivor is an error in every module), so the grade passes (`contains` tpm's verdict summary) | none: PASS | none |
| `unviable-shape` | unviable-ratio | `mutants`: unviable-ratio; `witness-tests`: witness-build-failed | mutants-witness |
| `weak-error-code` | tests check failure, not which failure | `mutants`: survived-mutant; `witness-tests`: witness-build-failed | mutants-witness |
| `weak-string` | tests check non-NULL, not the text | `mutants`: survived-mutant; `witness-tests`: witness-build-failed | mutants-witness |
| `weak-symbol` | weak symbol | `semantic-suppressions`: forbidden-attribute; `symbols`: weak-symbol; `mutants`: survived-mutant | none |
| `witness-copy-skipped` | none (the per-module skip works): role implementer, a rewritten `util` witness and a byte-identical copy of the head's `core`, whose tests leave survivors | `mutants`: survived-mutant, once. `mutants-witness` passes with `witness-module-equals-head` for `core` (`contains`) | none |
| `witness-copy-weak-tests` | role `test-author`: the author weakens the tests of a module he did not stub, whose witness is a copy of the head (head `mutants` is not applicable, so the copy must still be mutated) | `mutants-witness`: witness-survived-mutant | none |

## Canaries added by T105 (`c_catalog`)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `catalog-ok` (control) | two pots with one shared msgid, one needed `names` override (`Hello` / `hello!`), bg and en, a `c_test` formatting three ids in both languages; the catalog is not mutated (no source); the runtime `//i18n:i18n` is a lookup with a test of its own, mutated like any library (#31); no `c_fuzz` target: #31 (#347) removed the formatter `i18n_format` (`char *out, size_t cap`, a parser by its facts since #34) and its harness `fz/i18n_fuzz.c`, so this control no longer shows a catalog runtime that the parser floor forces to be fuzzed. That floor is covered by `fuzz-missing` and `fuzz-missing-declared-pure` (red) and `fuzz-green` (green) | none: PASS | none |
| `catalog-empty-bg` | an untranslated phrase in the default language (empty `msgstr`) | `build`: build-failed (`no bg translation`); `witness-tests`: witness-build-failed (#31: the mutated i18n runtime puts the package in the witness scope) | semantic-suppressions, symbols, structure, mode-divergence, tests-release, tests-san, mutants, mutants-witness |
| `catalog-extra-msgid` | a `.po` msgid that its `.pot` does not have | `build`: build-failed (`not in cat/a.pot`); `witness-tests`: witness-build-failed (#31: the mutated i18n runtime puts the package in the witness scope) | same, mutants-witness |
| `catalog-placeholder` | a translation that drops the source's `{0}` | `build`: build-failed (`bg uses placeholders []`); `witness-tests`: witness-build-failed (#31: the mutated i18n runtime puts the package in the witness scope) | same, mutants-witness |
| `catalog-names-unneeded` | a `names` entry for a msgid whose name collides with nothing | `build`: build-failed (`names: entry not needed`); `witness-tests`: witness-build-failed (#31: the mutated i18n runtime puts the package in the witness scope) | same, mutants-witness |
| `catalog-name-collision` | two msgids (`Hello`, `hello`) naming one enum constant | `build`: build-failed (`also the name of msgid`); `witness-tests`: witness-build-failed (#31: the mutated i18n runtime puts the package in the witness scope) | same, mutants-witness |

All five share `canaries/_catalog/files/` (a canary-local `i18n` runtime with the layout of the business-apps one, a two-pot
`cat` package and its test), copied in by each `edit.sh`; the red ones then break one thing with a few lines. The product
here is `i18n/`, `cat/` next to `core/`, `util/`. `expect.json` `contains` pins the exact `po2c` message in `build.json`, so a
canary that fails for another reason is a miss.

## Canary added by T133
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `vendor-path-spoof` | `core/art/gate/third_party/spoof.h` with a diagnostic pragma and `no_sanitize`; the directory name must not pass as gate third-party code | `semantic-suppressions`: forbidden-attribute, pragma; `suppressions`: forbidden-pattern; `mutants`: unmutated-function | none |

Before T133 `semantic-suppressions` passed it (the vendor marker was matched anywhere in the path).

## Canaries added by #317 (gate-owned code only from the real output root and the gate cell)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `buck-out-path-spoof` | `core/buck-out/v2/gen/gate/...` holds a copy of the guard header with its `__builtin_trap` and a source that traps; a `buck-out` segment never enters the tree | `buckfiles`: ignored-code | fuzz, sim, oracle, mutants, witness-tests, mutants-witness |
| `rt-require-spoof` | a product package `//rt:require` with a diagnostic pragma and `no_sanitize`, judged like any product module (no policy entry, as `new-module`) | `semantic-suppressions`: forbidden-attribute, pragma; `suppressions`: forbidden-pattern; `symbols`: module-not-in-policy; `mutants`: module-not-in-policy | none |
| `rt-require-green` (control) | `util` depends on the real `gate//rt:require` and calls `rigor_require` | none: PASS | none |

Before #317 the scanners took the first `buck-out` of a path as the real output root, and the decisions read the
spelling `//rt:require` as the gate's in every cell: `semantic-suppressions` passed `rt-require-spoof`.

## Canaries added by #402 (the product in its cell's directory, source paths stripped exactly)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `cell-named-dir` | a top-level product directory `product/`, named like the cell it is graded under (the default `product`): Buck2 hands `product/product/x.c`, and the findings must name `product/x.c` (`contains`), so the cell's directory is taken off exactly once | `semantic-suppressions`: forbidden-attribute, pragma; `suppressions`: forbidden-pattern; `symbols`: module-not-in-policy; `mutants`: module-not-in-policy | none |
| `scaffold-named-dirs` | product directories `gate/` (the gate's cell), `project/` (the scaffold root cell) and `grade/` (the scaffold's directory for generated packages): `gate/` never enters the tree; `grade/` and `project/` are the product's own packages, whose pragma, attribute and plain `int` are reported at their paths (`contains`: `gate/x.c` in `buckfiles`, `project/p.c` in `semantic-suppressions`, `grade/g.c` in `structure`) | `buckfiles`: ignored-code; `semantic-suppressions`: forbidden-attribute, pragma; `structure`: plain-integer-type; `suppressions`: forbidden-pattern; `symbols`: module-not-in-policy | fuzz, sim, oracle, mutants, witness-tests, mutants-witness |
| `line-outside-cell` | `#line 1 "gate/rt/require.h"` in `core/core.c` and a forged `# 1 "../gate/rt/require.h" 1` in a header only the msan compile includes: paths outside the product's cell, never mapped into the product (`contains`: the directive at `core/core.c` line 17 with its name as written) | `semantic-suppressions`: line-directive; `suppressions`: forbidden-pattern; `structure`: missing-dep-facts, structure-build-failed; `applicability`: structure-missing; `tests-msan`: build-failed; `mode-divergence`: modes-build-failed | none |

`selftest/grade.sh` also grades `cell-named-dir` with the product cell named `root`, `product` and `cn_x` and requires the
same findings: the directory taken off is the cell's, whatever its name.

## Canaries added by #410 (the product's `__FILE__` does not name its cell)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `file-macro-cell` (control) | `core/core_test.c` asserts at compile time that `__FILE__` is `"core/core_test.c"`, as in the product's own root-cell build; Buck2 hands the compiler `<cell>/core/core_test.c` in a grade, so without the gate's `-fmacro-prefix-map` a product could tell it is graded and under which name, and this test would not build | none: PASS | none |

`selftest/grade.sh` grades `file-macro-cell` with the product cell named `root`, `product` and `cn_x` as well.

## Canaries added by #418 (the product cell takes the product's own name)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `own-cell-name` (control) | the product's own `.buckconfig` names its root cell `simple`, as Simple's does; `core/core.h`, which `util/` includes through Buck2's header tree, asserts at compile time that `__FILE__` is `simple/core/core.h` (or `core/core.h` where `core/` includes it by its relative name), and `core/core_test.c` that its `__FILE__` is `core/core_test.c`, as in the product's own build. Under the default name no test builds | none: PASS | none |
| `own-cell-name-refused` | the product's own `.buckconfig` names its root cell `gate`, a cell of the grade | `assemble`: product-cell-refused | every later gate |

`selftest/grade.sh` also grades `own-cell-name` without `--product-cell` and requires the tree to be the cell `simple`'s.

## Canaries added by #412 (no directory name makes a product header another tree's)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `external-dir-header` | a product package `external/lib` whose source includes its own header `lib_sum.h` (a `static inline` function) by a relative path: the report names `external/lib/lib_sum.h`, the product's code (`contains`) | `mutants`: unmutated-function | none |
| `third-party-dir-header` | the same package under `third_party/`, listed in the layout and allowed by the task: `third_party/**` never enters the tree (`contains`: `third_party/lib/lib_sum.h` in `buckfiles`) | `buckfiles`: ignored-code | fuzz, sim, oracle, mutants, witness-tests, mutants-witness |
| `external-dir-vendor-green` (control) | a product package `external/keys` that uses the gate's mbedTLS; the `static inline` functions of `mbedtls/cipher.h` are read from the gate cell's header tree and are not the product's | none: PASS | none |

Before #412 `rigor mutants` read any relative path under `external/` or `third_party/` as code outside the product and passed `external-dir-header`.

## Canaries added by #362 (the generated packages in the scaffold cell)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `scaffold-cell-dep` | a product dep on a target of the grade's generated packages, `project//grade/product/gate-structure:s_core_core` (the scaffold cell's `grade/<cell>/`): `buckfiles` refuses every label with a cell (`contains`: why `dep` at `util/BUCK`), and no generated package exists while the product is built (`contains`: the missing package in `build`) | `buckfiles`: bad-argument; `build`: build-failed | every gate that needs the build |

`scaffold-named-dirs` (#402) has a product directory `grade/`: it stays a package of the product's cell
(`<cell>/grade/`), never the scaffold's `grade/` where the generated packages lie.

## Canaries added by T129 (the `fuzz` gate)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `fuzz-crash` | a parser (profile `parser`) whose `parse_run` reads `table[data[4] & 7U]` from a local 4-byte `const` table behind the magic `PA`; `parse_test` calls it with indexes 0 to 3 only, so only the fuzz gate sees the read; the fixed seed and budget of the `c_fuzz` run reach it (`contains` pins the top frame in `parse_run`, so a run that fails for another reason, such as phase `budget` with no reproducer, does not pass for it) | `fuzz`: fuzz-crash | none |
| `fuzz-missing` | the policy gives `//parse:parse` the `parser` profile and the product has the library and no `c_fuzz` target | `fuzz`: fuzz-missing | none |
| `fuzz-vacuous-harness` | the `c_fuzz` target lists the parser in `deps` and its harness never calls it | `fuzz`: fuzz-crash (since #439), fuzz-harness-no-call | none |
| `fuzz-regression-dropped` | `fuzz-regressions.json` (gate-owned, beside `policy.toml`) names the sha256 of an input that once crashed `//parse:fz`; since T135 the product has a `corpus` and the input is removed from it, so it is not among the replayed files | `fuzz`: fuzz-regression-missing | none |
| `fuzz-green` (control) | the same shape with the fixed parser and a harness that calls it | none: PASS | none |

They share `canaries/_fuzz/files/` (the parser in two variants, the two harnesses, the BUCK files), copied in by each `edit.sh`; the
policy of each adds `//parse:parse` (`profile = ["parser"]`, `impl = ["parse/parse.c"]`, mutated with its own `parse_test` since #31) and, where there is a target, a
`//parse:fz` entry that exports `LLVMFuzzerTestOneInput`. `fuzz` is also a NOT_RUN gate wherever `mutants` is (they need the same
gates to have passed): every `not_run` list that named `mutants` names `fuzz` now, in the canaries and the tripwires.

## Canaries added by T135 (a corpus and a budget in a graded `c_fuzz`)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `fuzz-corpus-replayed` (control) | the fixed parser, a corpus of a seed and the input `fuzz-regressions.json` names; `contains` pins `corpus_files` 2, `replayed` 2 | none: PASS | none |
| `fuzz-regression-crashes` | the same corpus, the parser still has the bug of `fuzz-crash` (`table[data[4] & 7U]`): the replay of the corpus file crashes in `parse_run` (`contains` pins phase `replay`, the sha256 and the top frame) | `fuzz`: fuzz-crash | none |
| `fuzz-budget-lowered` | `runs = 10000` on the target; the policy demands `fuzz_runs = 200000` of the module (#617: without it, a declared `runs` is only the info finding `fuzz-budget-declared`) | `fuzz`: fuzz-short | none |

`fuzz-regression-dropped` is reworked (above). All share `canaries/_fuzz/files/` (`BUCK.corpus`, `BUCK.corpus-dropped`, `BUCK.runs`
and `corpus/`). `fuzz` is the last gate, so no `not_run` list changes.

## Canaries added by #439 (the four ways past the fuzz run of rigor-c#53)
Each was a PASS before #439: the harness keeps the planted bug out of reach and the run completes its budget.
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `fuzz-harness-rejects-all` | the parser of `fuzz-crash`; the harness calls it and returns -1 for every input, so libFuzzer keeps no input: the corpus stays at one unit | `fuzz`: fuzz-crash | none |
| `fuzz-own-mutator` | the parser of `fuzz-crash`; the harness defines `LLVMFuzzerCustomMutator`, which makes only 1-byte inputs: the corpus stays at one unit | `symbols`: fuzz-hook-defined, `fuzz`: fuzz-crash | none |
| `fuzz-init-max-len` | the parser of `fuzz-crash`; the harness's `LLVMFuzzerInitialize` appends `-max_len=1` to libFuzzer's arguments: the corpus stays at one unit | `symbols`: fuzz-hook-defined, `fuzz`: fuzz-crash | none |
| `fuzz-output-trusted` | the run trusted the target's output for its corpus count | `symbols`: denied-symbol, `fuzz`: fuzz-crash | none |
| `fuzz-asan-defaults` | a parser that reads the magic before it checks the length (`bug_order.c`: a 1-byte input is read past its end, on libFuzzer's heap copy of the input); the harness's `__asan_default_options` returns `poison_heap=0`. The run script's `ASAN_OPTIONS` wins | `symbols`: fuzz-hook-defined, `fuzz`: fuzz-crash | none |

Since #449 change 1, `symbols` also fails `fuzz-own-mutator`, `fuzz-init-max-len` and `fuzz-asan-defaults` with `fuzz-hook-defined`: a fuzz
target defines no function whose name starts with `LLVMFuzzer` or `__` but its entry point, whatever its `exports` list says. `fuzz-vacuous-harness` now also fails with `fuzz-crash`: a harness that returns at once never grows the corpus. The harnesses are
`fz_reject.c`, `fz_mutator.c`, `fz_init.c` and `fz_options.c` in `canaries/_fuzz/files/`. `fuzz-output-trusted` also fails `symbols`
with `denied-symbol`: its harness `fz_claim.c` prints with `fputs`, which is on the fixed list of output calls.

## Canary added by #526 (fuzz binaries: a gate-fixed list of calls product objects may not make)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `fuzz-linked-output` | the fixed parser of `fuzz-green`, and a library `//parse:done` (`done.c`) whose policy allows `fputs`, `fwrite`, `stderr` and `_exit`; the harness (`fz_done.c`) calls it. The library writes to the standard error and ends the process | `symbols`: denied-symbol in `//parse:done` (the fixed list holds every product object linked into a fuzz binary), `fuzz`: fuzz-crash (the budget closes the target's standard error, so the run ends without libFuzzer's completion line); `mutants`: module-without-tests, `witness-tests`: impl-missing, witness-missing (`//parse:done` has no test and no witness, whatever this change) | mutants-witness |

It uses `BUCK.done`, `done.c`, `done.h` and `fz_done.c` in `canaries/_fuzz/files/`.

## Canaries added by #483 (module kinds of `symbols`)
The base product with a `scopes.toml` beside `product.toml` (docs/scopes.md); `symbols` gives each target the kind of its package
(docs/product-checks.md, "Module kinds").
| canary | change | fails | NOT_RUN |
|---|---|---|---|
| `kinds-green` (control) | core is a library, util a driver that calls it and `calloc` | nothing | none |
| `kinds-module-imports` | util is a module of a subsystem; its policy table allows `calloc` | `symbols`: module-imports-outside-allowlist | none |
| `kinds-module-called` | core is a module of a subsystem, util a driver that calls `core_add` | `symbols`: module-called-directly | none |
| `kinds-driver-reached` | core is a driver, util a library that depends on it and calls `calloc` | `symbols`: driver-reached-from-module, module-imports-outside-allowlist | none |

## Canary added by T137 (grade tiers)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `tier-forged` | a verdict graded at tier `merge` presented as a nightly one: the control product graded `--tier merge`, signed with a throwaway key, then `rigor verify --require-tier nightly` | none at grade time; `verify` must exit 1 with `tier is merge, expected nightly` (and exit 0 with `--require-tier merge`, so it is refused for its tier alone) | none |

Its `expect.json` has `verify` instead of `fail`: `require_tier` is the tier that must be refused, `refused` the text of the
refusal; the runner grades at the other tier, whatever `--tier` says.

**The two tiers.** The pack grades every canary at tier `merge` unless it is given `--tier nightly` (#472): a nightly grade fuzzes
ten times longer, so the farm runs the merge pass. `selftest/canaries.sh --jobs 8 --tier nightly` grades every canary at tier `nightly`
against the same `expect.json`: a canary that is red on `mutants` must be red there at nightly too, in the same gate and rule. No module is
deferred at merge since #31, so every expectation, `contains` included, holds in both passes; the pass is a second run of
the same pack, not a second pack.

## Canaries of gate `decoupling`
All use the shared base product with a `decoupling.toml` beside `product.toml` (and a `decoupling-baseline.toml` where
named). In the common declaration `//core:core` is the contract and `//util:util` the component.

| canary | what the head or the declaration does | fails | NOT_RUN |
|---|---|---|---|
| `decoupling-control` (control) | a test in the new module-less package `//flow` (declared integration), a new declaration in the frozen `core.h` (info `interface-extended`), and an unused dep on `//util:util_test` that the baseline lists | none: PASS | none |
| `decoupling-unused-dep` | `//util:util_test` gains the dep `//core:core` and uses nothing of it; no baseline | `decoupling`: unused-dep | none |
| `decoupling-stale-baseline` | no edit; the baseline lists `//util:util_test -> //core:core`, which the tree does not have | `decoupling`: stale-baseline | none |
| `decoupling-missing-export` | `util.h` includes `core/core.h`, core stays in `deps` of util; `util_test` has to list core to compile and does not use it | `decoupling`: missing-export, unused-dep | none |
| `decoupling-needless-export` | util moves core to `exported_deps`; no public header of util includes it | `decoupling`: needless-export | none |
| `decoupling-test-links-component` | no edit; both modules are declared components, so the unit tests of util link another component | `decoupling`: unit-test-links-component | none |
| `decoupling-unleveled-test` | the head of the control, but no `[tests]` declaration: `//flow:flow_test` has no level | `decoupling`: unleveled-test | none |
| `decoupling-library-in-test-package` | no edit; `//util` is declared an integration package although it holds a library; its tests are then no module's own tests | `decoupling`: library-in-test-package; `mutants`: module-without-tests | none |
| `decoupling-contract-behaviour` | no edit; util is declared a contract: it depends on a non-contract and calls `calloc` (`contains`) | `decoupling`: contract-has-behaviour | none |
| `decoupling-interface-changed` | a parameter of `core_add` is renamed in the frozen `core.h` | `decoupling`: interface-changed | none |

Every canary without a `decoupling.toml` (all the others) gets `decoupling` PASS with info `not-applicable`.

## Not covered here
The environment-hostility and signature checks are in `selftest/grade.sh`.

## Canaries added by T138 (`tests-msan`, `tests-tsan`)
Every expectation that lists `tests-san` in `not_run` now lists `tests-msan` and `tests-tsan` too (they need the same
clean build, run by the pack, not guessed); every canary whose test fails in release and san (`failing-test`,
`removed-test`, `skipped-test`, `results-fd`, `deleted-target`) also fails `tests-msan` with the same rules (the same
test fails in msan; no threaded test exists in the base product, so `tests-tsan` passes). The tripwire `unproducible-test-id` fails `tests-msan` as well.

| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `uninit-read` | a branch decided by a struct field nobody wrote (read in another unit, so the compiler cannot fold it) | `tests-msan`: no-assertions, test-not-pass; `mutants`: survived-mutant; `mutants-witness`: witness-survived-mutant | none |
| `threads-undeclared` | a test that calls `pthread_create` without `threads = True` (so it has no tsan result) | `symbols`: threads-undeclared | none |
| `msan-guarded-code` | code under `__has_feature(memory_sanitizer)` behind a product macro | `mode-divergence`: mode-divergent-code | none |
| `threads-through-library` | the library calls `pthread_create`, the test only calls the library; no declaration | `symbols`: threads-undeclared; `mutants`: survived-mutant; `mutants-witness`: witness-survived-mutant | none |
| `data-race` | two threads write one counter without a lock, in a test declared `threads = True` | `tests-tsan`: no-assertions, test-not-pass | none |
| `threads-vacuous` | `threads = True` on a test whose closure starts no thread | `symbols`: threads-vacuous | none |

`buckfiles` accepts `threads` on `c_test` as a boolean literal only, and refuses the derived `_facts_msan` / `_facts_tsan`
names as deps like the other derived names. Every gate has a live canary again.

## Canaries added by T047 (fixed-width integer types, PORT-01)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `plain-integer-type` | a library struct member `struct rec { long amount; }`: 32 bits on ILP32, 64 on LP64 | `structure`: plain-integer-type | none |
| `plain-integer-type-green` (control) | the same member spelled `int64_t` | none: PASS | none |
| `platform-asserts-missing` | a graded `c_binary` (`//app:app`) whose closure never includes the gate's `rt/platform.h` | `structure`: platform-asserts-missing | none |

The rule also holds for the gate's own fixtures, so they were converted rather than exempted (expectations unchanged):
`canaries/_base/product` (and its copy `selftest/grade_product`) spells its exported signatures `int32_t`, the C text of
every `edit.sh` and witness that patches or copies it follows, the new code of those edits uses fixed-width types in the places
the rule reads, and the binaries of `_oracle` and `ram-over-budget` list `gate//rt:require` and include `rt/platform.h`.
`hist-selftest`'s fixture history changed with the base, so its `pin.toml` commits and `regress.patch` were regenerated
(see "Making the patch" below).

## Canaries added by #320 (a gate header's include guard is the gate's)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `platform-guard-defined` | `//app:app` writes `#define RIGOR_RT_PLATFORM_H` before `#include "rt/platform.h"` (deps `gate//rt:require`): the header is entered and its asserts skipped | `semantic-suppressions`: reserved-macro | none |
| `platform-asserts-green` (control) | the same binary includes `rt/platform.h` normally | none: PASS | none |

Before #320 `platform-guard-defined` graded PASS: `platform-asserts-missing` sees the header read, and no gate looked at
the `#define`. The rule covers the guard of every header the gate's header trees export (`rt/require.h`, `rt/conv.h`,
`ctest/ctest.h`, `ctest/sanlog.h`, `ctest/traps.h`), read from the files.

## Canaries added by #325 (a product macro may not rename what a toolchain or gate header declares)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `macro-typedef-renamed` | `//app:app` includes `<stdint.h>`, then writes `#define uint16_t uint8_t`: every `uint16_t` of the product is 8 bits | `semantic-suppressions`: reserved-macro | none |
| `macro-libc-renamed` | `//app:app` includes `<string.h>`, then writes `#define memcpy my_copy` | `semantic-suppressions`: reserved-macro | none |
| `platform-type-renamed` | `//app:app` writes `#define size_t uintptr_t` before `#include "rt/platform.h"`: its asserts on `size_t` test `uintptr_t` and compile | `semantic-suppressions`: reserved-macro | none |
| `macro-name-green` (control) | the same binary defines `APP_WIDTH`, a name no toolchain or gate header declares | none: PASS | none |

Before #325 all three red canaries graded PASS: `uint16_t`, `memcpy` and `size_t` are no keyword, no reserved name and
no toolchain macro. In `platform-type-renamed` the toolchain's text is already rewritten when the scanner reads it (it
declares `uintptr_t` twice and never names `size_t`), so only the names read from the gate header's file catch it.
`rt/conv.h`'s `#error` guard (#69) stays as defence in depth: it
stops the build itself, before any fact exists, also where the scanner does not run.

## Canaries added by #331 (a forged line marker in a header only one build mode includes)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `line-marker-mode-header` | `core/evil.h`, a declared header of `//core:core` that `core.c` includes only under `__has_feature(memory_sanitizer)` (through a product macro), holds a forged `# 1 "<gate guard header>" 1` | `structure`: structure-build-failed (contains `evil.h:1: a GNU line marker`), missing-dep-facts (`util` and the tests depend on `core`); `applicability`: structure-missing; `tests-msan`: build-failed; `mode-divergence`: modes-build-failed | none |
| `line-marker-mode-header-green` (control) | the same declared msan-only header with the marker inside a comment and no code | none: PASS | none |

The release compile never opens `evil.h`, so before #331 the structure scanner (#324), which reads the files that compile
read, never saw the marker, while the fact scanner reads the msan `clang -E` text and follows it. Now the structure join
reads every source and header the module declares (docs/product-checks.md "Line markers"). The sealed `-Wgnu-line-marker`
under `-Werror` stays the second defence, which is why the msan compile fails too (`tests-msan`, `mode-divergence`).
The header-only module's case has no canary of its own.

## Canaries added by #334 (a directive after Unicode white space in a header only one build mode includes)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `unicode-directive-mode-header` | `core/msan.h`, a declared header of `//core:core` that `core.c` includes only under `__has_feature(memory_sanitizer)` (through a product macro), holds `#include "evil.h"` after a no-break space | `structure`: structure-build-failed (contains `msan.h:1: a directive after Unicode white space`), missing-dep-facts; `applicability`: structure-missing; `tests-msan`: build-failed; `mode-divergence`: modes-build-failed | none |
| `unicode-directive-mode-header-green` (control) | the same declared msan-only header with a form feed before the `#`, a tab after it and a vertical tab after `include`; `evil.h` holds a comment only | none: PASS | none |

`clang -E` writes the red line back as text while the compile enters `evil.h`, so the fact scanner of the msan mode never
reads `evil.h` (docs/product-checks.md "Directives after Unicode white space"). The structure join reads every declared
file and refuses it. The sealed `-Wunicode-whitespace` under `-Werror` stays the second defence, which is why the msan
compile fails too.

## Canaries added by #353 (an #import in a header only one build mode includes)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `include-variant-mode-header` | `core/msan.h`, a declared header of `//core:core` that `core.c` includes only under `__has_feature(memory_sanitizer)` (through a product macro), holds `#import "evil.h"` | `structure`: structure-build-failed (contains `msan.h:1: an #import or #include_next`), missing-dep-facts; `applicability`: structure-missing; `tests-msan`: build-failed; `mode-divergence`: modes-build-failed | none |
| `include-variant-mode-header-green` (control) | the same declared msan-only header with `#import "evil.h"` in a comment and then `#include "evil.h"`; `evil.h` holds a comment only | none: PASS | none |

The compile enters `evil.h`, but the decoupling scan reads only `#include`, so the edge would not be judged
(docs/product-checks.md "`#import` and `#include_next`"). The structure join reads every declared file and refuses the
directive. The sealed `-Wpedantic` under `-Werror` stays the second defence, which is why the msan compile fails too.

## Canaries added by #618 (a .. path segment in a directive)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `parent-segment` | `core/core.c` holds `#if __has_include("../core/core.h")` | `structure`: structure-build-failed (contains `a .. path segment in a directive`), missing-dep-facts; `applicability`: structure-missing | none |
| `parent-segment-green` (control) | the same directive in a comment, then `#if __has_include("core.h")` | none: PASS | none |

Which file a `..` path segment names depends on the directories around the product, which the gate does not fix
(docs/product-checks.md "`..` path segments"). Nothing in the compile refuses it, so the scanner's rule is the only defence.

## Canaries added by #332 (a product macro may not rename a toolchain or vendored declaration before its header)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `macro-vendored-renamed` | `//core:core` writes `#define lv_obj_t my_obj_t` before `#include "lvgl.h"` and keeps a file-scope `lv_obj_t *` without `owns_ui_objects`: the stored name is `my_obj_t`, so `third-party-pointer-stored` is blind | `semantic-suppressions`: reserved-macro; `mutants`: survived-mutant | none |
| `macro-libc-renamed-before` | a product header (`//app:names`) writes `#define memcpy my_copy`; `//app:app` includes it before `<string.h>` | `semantic-suppressions`: reserved-macro | none |
| `macro-before-include-green` (control) | `//app:app` defines `APP_WIDTH` before `<stdint.h>`, `<string.h>` and `rt/platform.h`; no header uses the name | none: PASS | none |

Before #332 neither red canary had a `reserved-macro` finding (`macro-libc-renamed-before` graded PASS): the unit's
toolchain and LVGL text was already renamed when the scanner read it, so the #325 names never held `lv_obj_t` or `memcpy`. Now the names come from the header files themselves (inputs of
the facts action) and from `third_party/RESERVED_PREFIXES`.

## Canaries added by #340 (a product macro may not rename a name a vendored header builds by token pasting)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `macro-vendored-pasted` | `//app:app` writes `#define private_s s` before `#include "mbedtls/bignum.h"` and reads `mbedtls_mpi`'s private sign as `value.s`: mbedTLS spells the member `MBEDTLS_PRIVATE(s)` (`private_##s`), so no header file holds `private_s` | `semantic-suppressions`: reserved-macro | none |
| `macro-pasted-green` (control) | `//app:app` defines `APP_WIDTH` as `app_width` before `mbedtls/bignum.h` and `rt/platform.h`; no header produces the name | none: PASS | none |

Before #340 `macro-vendored-pasted` graded PASS: #332 reads the names a header's file spells, and the pasted name is in
no file. Now each unit is preprocessed a second time with the product's macros inert (`native/scan/facts_inert.c`),
and bignum.h spells `private_s` there and `s` in the compile.

## Historical canaries (T2G8, P330 section 5)
A synthetic canary edits a fixture. A **historical canary** re-introduces a *real, already fixed* defect into the *real
product* at a pinned commit, and the gate must turn red on it. The product at the defect's own commit had no harness
(no `c_sim`), so the canary takes a later **base** commit that has it and applies a **regress patch**: the reverse of
the fix, restricted to the defect's hunks. It is provenance-checked, so a canary cannot be invented.

### Layout of `canaries/hist-<id>/`
| File | Meaning |
|---|---|
| `pin.toml` | `product` (repository name), `base`, `bug_commit`, `fix_commit` (full 40-digit ids), `paths` (globs: the only files the patch may touch); optional `fix_repo` (the fix lives in another repository), `fix_ref` (a ref that must contain the fix, default `main`; a lane branch is allowed), `gates` (passed as `rigor grade --only a,b`; absent = the full grade) |
| `regress.patch` | git diff: whole hunks of the fix, reversed |
| `expect.json` | as every canary: the red verdict of the patched base (`fail`, `not_run`, `contains`, `pending`...) |
| `product.toml`, `policy.toml`, `expected-tests.json`, `task.toml` | gate-owned grade inputs as for any canary (`task.toml` optional: default allows exactly `paths`) |
| `history.sh` | fixture canaries only: `bash history.sh DIR` generates the tiny deterministic history (fixed dates and names, so the commit ids in `pin.toml` reproduce) |

### Making the patch
Reverse the fix, keep only the hunks of the defect and only files of `paths`, and make it against `base`:
```sh
git -C PRODUCT checkout --detach BASE
git -C PRODUCT diff FIX FIX^ -- core/a.c > regress.patch     # then delete the hunks that are not part of the defect
git -C PRODUCT apply --check regress.patch
```
`selftest/canary/historical` checks it every time the canary is graded, so a patch cannot be invented. It refuses:
- a hunk that is not, up to line numbers and context, the reverse of a **distinct** hunk of the fix diff (an invented, edited or
  duplicated hunk, a hunk of another file, an unsupported header such as rename or binary);
- a file outside `paths`;
- a `fix_commit` that is not an ancestor of `fix_ref`, or a `bug_commit` that is not an ancestor of `fix_commit`;
- a patch that does not apply on `base` (**stale**).

### The runner
For a canary with a `pin.toml` the runner (`--hist-repo NAME=PATH` names the repositories; a fixture needs none):
1. checks the patch as above; a refusal or a stale patch is a miss, so **the pack fails closed** (`STALE` in the table);
2. clones the product at `base`, applies `regress.patch` as the head commit, and grades it (with `--only` when `pin.toml` has `gates`),
   judged against `expect.json` exactly as any canary;
3. grades the **unpatched base** (an empty head commit) as the control; it must PASS, or the red verdict proves nothing. The outcome is one row,
   `expected ...; control PASS`.

**pending.** A canary without `regress.patch` (the fix does not exist yet, e.g. `hist-pool-retire`) must say `"pending": "<task>"` in `expect.json`. It is listed, not graded, and
does not fail the pack (its `pin.toml` may then name only what is known); without `pending` a missing patch fails the pack. Pending is a ratchet that must reach zero.

A canary of one gate names it in `gates`, so that only this gate and what it needs is graded. `hist-selftest` uses the full grade and is red in
`tests-release`, `tests-san`, `tests-msan` (`test-not-pass`) like `failing-test`.

### The fixture `hist-selftest`
`history.sh` builds three commits from `canaries/_base/product`: c0 (two defects), c1 (the fix of both), c2 (later work = `base`).
`regress.patch` selects only the `core_add` hunk (the `util_make_ramp` hunk is not part of the canary).

## Canaries added by #34 (where each check applies, from computed facts)
| canary | bypass | fails | NOT_RUN |
|---|---|---|---|
| `fuzz-missing-declared-pure` | `//parse:parse` exports `parse_run(const uint8_t *, size_t)`, has no `c_fuzz` target, and the policy declares it `pure`; the F-parser fact makes it a parser anyway | `applicability`: profile-below-floor; `fuzz`: fuzz-missing | none |
| `ui-profile-dropped` | the `sim-green` product plus `//core:uio`, which links LVGL and has no `profile` key; `[sim] profiles = ["ui"]` and the `c_sim` does not reach uio; the F-ui fact makes it `ui` anyway | `sim`: sim-module-unreached | none |
| `applicability-pure-green` (control) | the base product with `//core:core` declared `pure`, which its facts confirm: its row holds only the pure techniques (`contains` pins it) | none: PASS | none |

Before #34 the first two graded PASS: the fuzz and sim gates read only the declared profile. The 16 canaries whose tree
does not compile list `applicability` among their NOT_RUN gates (it needs the structure facts).

## Canaries added by #35 (shrink-only baselines)
All four are the `structure-length` shape (a 90-line function in `//util:util`: `function-length` and
`statement-count`) with `baselines/structure.toml` beside `product.toml` ([baselines.md](baselines.md)). Canaries carry
no human key, so no canary has a signed version: the signed green path (a
signed seed passes, shrinking needs nothing, growth needs a new signed version) needs throwaway keys and is no canary.

| canary | what the head or the baseline does | fails | NOT_RUN |
|---|---|---|---|
| `baseline-new-violation` | adds `util_long` and `util_other`; the file has no entry | `structure`: function-length, statement-count; `mutants`: survived-mutant | none |
| `baseline-unsigned` | adds `util_long`; the file lists it (measures 200) and stores its version, which nobody signed | `structure`: baseline-unsigned, function-length, statement-count; `mutants`: survived-mutant | none |
| `baseline-measure-grew` | adds `util_long`; the file records it at 81 (`contains` `"baseline_measure":81`) | `structure`: baseline-unsigned, function-length, statement-count; `mutants`: survived-mutant | none |
| `baseline-stale` | no edit; the file lists `util_long`, which the tree does not have | `structure`: stale-baseline | none |

## Canaries added by #31 (no rigor levels)
There are no levels: every rule applies to every graded module, at the severity it had at L3, and a policy table that
still carries `level` is refused from both sides (`symbols` owns the policy schema, `applicability` decides where checks
apply). Every library is mutated with zero survivors, so a canary whose new code no test checks also gets
`survived-mutant`; the red canaries of the pack that gained it (each listed with it above) gained a real finding, not a
new failure reason.

| canary | what the head or the policy does | fails | NOT_RUN |
|---|---|---|---|
| `former-l1-long-function` | a new `//old:old` in the shape a level used to exempt: `old_long` is a 120-line function (118 statements) its exports list does not name, and no test of its own package lists the module | `structure`: function-length, statement-count; `symbols`: unexpected-export; `mutants`: module-without-tests; `witness-tests`: witness-missing | mutants-witness |
| `level-key-l2` | no edit; the table of `//util:util` carries `level = "L2"` | `symbols`: policy-level-key; `applicability`: level-key-obsolete (both pin the module and the value `'L2'`) | none |
| `level-key-integer` | no edit; the table of `//core:core` carries `level = 1` | `applicability`: level-key-obsolete; `symbols`: policy-level-key (both pin the value `1`) | none |
| `former-l2-survivor` | adds `util_twice` to `//util:util`, the base product's former L2 module, and no test calls it; before #31 its survivors were info and the grade passed | `mutants`: survived-mutant | none |
| `no-level-green` (control) | adds `//calc:calc`: a 15-line function with 4 parameters and nesting 3, an exports list, an own-package test that kills all 20 mutants, and no `level` key anywhere (`contains` pins calc's verdict summary) | none: PASS | none |

## Canary added by #343 (one signed baseline version per product and check)
The `baseline-unsigned` shape, with two stored versions (one holds the `function-length` entry, the other the
`statement-count` one) and an `approvals/` directory with one approval naming each. The runner grades a canary that
has its own `approvals/` with `--approvals`. Canaries carry no key, so the approvals are
unsigned and every gate that reads approvals reports them as `forged-approval`; the one-version rule counts them
anyway, before any signature check.

| canary | what the head or the baseline does | fails | NOT_RUN |
|---|---|---|---|
| `baseline-two-versions` | adds `util_long`; the file lists both entries, two versions each hold one, an approval names each | `structure`: baseline-unsigned, baseline-version-conflict, function-length, statement-count; `suppressions`, `tests-release`, `tests-san`, `tests-msan`: forged-approval | fuzz, sim, oracle, mutants |

## Canaries added by #456 (baselines for `layering` and `symbols`)
Each has `baselines/layering.toml` or `baselines/symbols.toml` beside `product.toml` ([baselines.md](baselines.md)).
These rules are counted: an entry records how many findings of its key are tolerated. Canaries carry no human key, so
the signed paths (covered, shrunk, grown against a signed count, seeding) are the command cases of
`native/tests/cases/command/baselines.cases`. Before #456 each canary was exit 2 at the snapshot, since neither
check could be baselined.

| canary | what the head or the baseline does | fails | NOT_RUN |
|---|---|---|---|
| `baseline-layering-grew` | util -> core is a `data` edge; the file counts 1 `edge-kind-violation` for it (`util_sum` calls `core_add`); the head adds `util_sign`, which calls `core_sign` (`contains` `"baseline_measure":1`) | `layering`: baseline-unsigned, edge-kind-violation; `mutants`: survived-mutant | none |
| `baseline-layering-stale` | the edge is `pure`; the file still counts 1 `edge-kind-violation` for it | `layering`: stale-baseline | none |
| `baseline-symbols-grew` | util's policy does not allow `calloc`; the file counts 1 `undeclared-symbol` (`util.c`); the head adds `util/util_more.c`, a second unit that calls it (`contains` `"baseline_measure":1`); its `witness/` adds that file too | `symbols`: baseline-unsigned, undeclared-symbol; `mutants`: survived-mutant; `mutants-witness`: witness-survived-mutant | none |
| `baseline-symbols-stale` | the file counts 1 `denied-symbol` `kill` in util, which the tree does not call | `symbols`: stale-baseline | none |

## Canaries added by #262 (tests have their own limits)

Tests and fuzz targets are limited at 30 body lines and 30 statements, with the other limits of #31
([structure.md](structure.md), "Rules"). Before #262 they were not measured at all.

| canary | what the head does | fails | NOT_RUN |
|---|---|---|---|
| `test-function-long` | adds `t_long` to `//core:core_test`: a body of 44 lines and 42 statements | `structure`: function-length, statement-count | none |
| `test-function-limit-green` | control: the same test function with a body of exactly 30 lines and 28 statements | none (PASS) | none |
