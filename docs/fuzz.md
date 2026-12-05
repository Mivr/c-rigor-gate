# Fuzzing: `c_fuzz` with a corpus, and the judge `rigor fuzz` (T126, P003 §7.2, G23)

`rigor grade` runs the judge as the gate `fuzz` (T129; `docs/grade.md`, "Fuzz in the pipeline"): it builds every `c_fuzz` target in
`toolchains//:linux_fuzz`, collects the outputs into the results directory below and judges them.

## The rule: `c_fuzz`

```
c_fuzz(
    name = "fz",
    srcs = ["fz_fuzz.c"],
    deps = ["//parser:parse"],          # the module(s) the harness calls, by their public header
    corpus = ["corpus/seed", "corpus/crash-1"],   # files of the product; default: none
    runs = 500000,                      # optional budget in runs; default 200000 at merge, 2000000 at nightly (rules/fuzz.bzl)
)
```

`corpus` is a list of plain relative file paths of the package (never a label, never `..`). In a graded product the build file
is checked by `rigor buckfiles` (T135): `corpus` takes exactly the form `srcs` takes on a `c_fuzz`, a list of string literals (no
`glob`: list every file), and `runs` is an integer literal; anything else is `bad-argument`. `runs` above the sealed
maximum, or not an integer, is a loading error. A seed directory of the package that `corpus` does not name in full fails
the run (below). The macro `fuzz_run` with the defaults and the argument checks lives in `rules/fuzz.bzl`, the rule (the
action) in `rules/fuzz_rule.bzl`; `c_fuzz` in `rules/c.bzl` only forwards.

The run action does, in this order, under the same hermetic symbolizer and fatal sanitizer options as `<name>_results`, plus
the ASan options a harness could weaken with its own `__asan_default_options` (`_FUZZ_ASAN` in `rules/fuzz_rule.bzl`: heap poisoning,
the string and memory interceptors, the signal handlers, the quarantine, the exit code and others, each at its default or
stricter). The sanitizer reads `ASAN_OPTIONS` after the harness's defaults, so these values always win:

1. **replay**: every corpus file once, one process per file (`-runs=0 <file>`), in the order of the files' sha256
   (independent of file names). A crash here is a regression, and the replay stops at it. The replay runs with
   `-rss_limit_mb=0`: libFuzzer's memory watch thread can report a leak that does not exist when the process ends at the same
   moment (15 of 4,000 runs in the fuzz trial of 2026-12-02, none without the thread).
2. **budget**: `-seed=1 -runs=N`, seeded with the corpus. The action copies the corpus files into the scratch space
   under their sha256 and passes them as `-seed_inputs=@<list>`, not as a corpus directory: libFuzzer reads a corpus
   directory again every second (`-reload=1`), so what it fuzzes would depend on the clock. New units are never kept
   (a nightly campaign will store them, later).

Both phases run under `setarch -R` (`personality(ADDR_NO_RANDOMIZE)`): libFuzzer puts pointer values and code addresses
into its compare tables, so with address randomisation the same command finds other inputs, or another crash, from one
run to the next. With both, the same binary, corpus and budget gave the same verdict, report and reproducer in every
repeat measured (on one kind of worker; between kernels or machines with other memory limits it is not measured). The worker
must allow the call (docs/toolchain.md, "The farm prerequisite"); when `setarch -R` fails the action fails, with no
verdict. Self-test: `selftest/fuzz.sh` fuzzes a target whose crash input holds two bytes of the C library's load
address; two cold runs must give the same reproducer.

The budget is a number of runs, never a time, so the action is deterministic and cacheable; a wall-clock limit is only the
timeout that fails it. Without a corpus the action behaves as before (same command line, same report).

| Output | Content |
|---|---|
| `[verdict]` | `pass`, or `fail rc=<status>`, written after the target exited; `pass` needs exit 0, libFuzzer's `Done N runs`, and a corpus of more than one unit at the end of the budget (below) |
| `[report]` | the symbolized report; with a corpus a line `replay: K of M corpus files` |
| `[crash]` | the reproducer; empty on a pass. For a replay crash it is the corpus file itself (libFuzzer writes no artifact for it) |
| `[stats]` | `stats.json`, exactly `runs_done`, `corpus_files`, `replayed`, `phase` (`replay` or `budget`, where it stopped), `reproducer_sha256` (empty on a pass). Nothing volatile |
| `[replayed]` | the sha256 of every corpus file replayed without a crash, sorted, one per line (the judge needs it for regression inputs) |

`runs_done` is libFuzzer's `stat::number_of_executed_units` of the budget run (also printed after a crash; a fixed seed
makes it the same on every run); 0 when the replay stopped.

**The corpus must grow.** The last `DONE` status line of the budget run gives the size of libFuzzer's corpus. A run whose corpus
is not larger than one unit fails (`fail rc=0`, and the report says `corpus: N unit(s) at the end of the budget`), even if it
completed its runs: the fuzzer never found a second input that does something different, so it fuzzed nothing. A harness that
returns -1 for every input (libFuzzer keeps no input), ignores its input, or limits the fuzzer to one kind of input (its own
`LLVMFuzzerCustomMutator`, or `-max_len=1` added in `LLVMFuzzerInitialize`) ends that way. An honest harness grows the corpus
within a few runs: the smallest final corpus of the 15 harnesses of the fuzz trial was 3 units. The judge sees such a run as
`fuzz-crash` with phase `budget` and no reproducer.

## Nightly: a dictionary, value profile and a kept corpus (#449 change 8)

A grade at `-c rigor.fuzz_tier=nightly` adds three things to every fuzz run (`rules/fuzz_nightly.bzl`). A merge grade gets
none of them: the macro passes the rule no nightly attribute, so the run script, its command line and the action key are
those of a merge run (a merge build after this change was a cache hit on the actions of the build before it).

- **A dictionary** (`[dict]`, action `fuzz_dict`): the string, character and integer constants of the sources and headers
  of the modules in the target's `deps` (their `<module>_csrc`, as `structure` reads them), one libFuzzer entry per constant of
  2 to 64 bytes. Comments and `#include` lines are left out; an integer above 255 also gives its 2-byte or 4-byte form in both
  byte orders. The harness's own `srcs` are not read. The run passes it as `-dict=`, unless it is empty.
- **Value profile** (`-use_value_profile=1`): libFuzzer also keeps inputs that bring the operands of a comparison closer.
- **A kept corpus, pinned by hash.** The files of the directory `<name>.kept/` beside the `BUCK` file are extra seed inputs
  of the budget, at nightly only, and never replayed. Each file must be named by the sha256 of its bytes; a file whose name and
  bytes disagree fails the action ("is not named by its sha256"), so a kept input can change only under a new name. A passing
  nightly run writes the next kept corpus, `[kept]`: the seeds, the kept files and the new units of the run, reduced with
  `-merge=1` (with value profile) and named by their sha256. The product commits it as `<name>.kept/` when it chooses; nothing
  does that automatically. A failing run leaves `[kept]` empty.

The report gets one more line, `nightly: dictionary of D entries, value profile, K kept corpus file(s); next kept corpus: N
file(s)`. New units go to an output directory that libFuzzer reads once (`-reload=0`), so a nightly run repeats like a merge
run. The `[kept]` and `[dict]` sub-targets exist only at nightly; `rigor fuzz` does not read them, and the judge and its
results are unchanged.

```
tools/buck2 build --target-platforms toolchains//:linux_fuzz -c rigor.fuzz_tier=nightly //x:fz[kept] --show-output
```

Self-test: `selftest/fuzz.sh`, the three `nightly:` steps.

## The judge: `rigor fuzz`

```
rigor fuzz --results DIR --policy P.toml --facts DIR [--applicability T.json] [--regressions R.json] [--out F]
```

**Applicability** (#34): `T.json` is the applicability table (docs/profiles.md); every module whose row holds the technique
`fuzz` must be fuzzed, which is the F-parser fact (an exported function with a byte-buffer parameter directly followed by an
integer), whatever the policy declares. `rigor grade` always passes the table its `applicability` gate wrote. The policy
below can only add to it.

Exit 0 PASS, 1 FAIL, 2 on any malformed input (unknown key, stray file, bad JSON, inconsistent stats, a result for
something that is not a `c_fuzz` target of the facts, a policy module without facts).

**Policy** (`policy.toml`, gate-owned; only these keys are read here):

```
[module."//parser:parse"]
fuzz = true            # some c_fuzz target must list the module in `deps`
fuzz_runs = 200000     # optional: the runs a target must complete (default 200000, at most 2000000)
```

A module is required when it has `fuzz = true` **or** its `profile` list contains `parser` (T127; `profile` is a name or a list of
names, and `fuzz_runs` is then allowed without `fuzz = true`). A required target is a `c_fuzz` target that lists a required module in `deps`; its budget is the largest `fuzz_runs`
of those modules. The budget comes from the policy, not from the product, so a product cannot lower it with `runs`.

**Results directory** (flat, nothing else in it): `index.json` = `{"<target label>": "<id>"}`, and per id `<id>.stats.json`,
`<id>.verdict`, `<id>.report`, `<id>.replayed`, and optionally `<id>.crash` (its sha256 must equal `reproducer_sha256`).
These are the outputs of the run action; `rigor grade` collects them.

**Regressions** `R.json` is gate-owned: `{"<target label>": ["<sha256>", ...]}`, the inputs that once crashed. In a grade it is
`products/<p>/fuzz-regressions.json`, bound into the verdict (`inputs.fuzz_regressions_sha256`).

| Finding | Severity | When |
|---|---|---|
| `fuzz-missing` (`module`) | error | a module that must be fuzzed (its table row holds `fuzz`, or `fuzz = true`, or a declared `parser`) that no `c_fuzz` target lists in `deps` |
| `fuzz-harness-no-call` (`target`, `module`) | error | the harness references no symbol that the module defines (symbol facts, as the `symbols` gate reads them) |
| `fuzz-crash` (`target`, `phase`, `reproducer_sha256`, `top_frame`, and `frame_refused` when set) | error | the run did not pass; `top_frame` is the first symbolized frame of the report (`function file:line:col`, a file of the product's cell by its path in the cell, #402), or empty. A frame whose path begins with the cell's directory but that the gate refuses (it leaves the cell, is empty or starts in `buck-out`; the product can write it with `#line`) is kept as written and `frame_refused` gives the reason (#411) |
| `fuzz-not-run` (`target`) | error | a required target without results |
| `fuzz-short` (`target`) | error | a passing run with fewer `runs_done` than its budget |
| `fuzz-regression-missing` (`target`, `sha256`) | error | an input of `R.json` that is not among the replayed files (also for a target that is gone). Not reported while the replay of that target stopped at a crash: that is `fuzz-crash` already |
| `fuzz-empty-corpus` (`target`) | info | the target has no corpus |

Findings are sorted and byte-identical on rerun; counts (`runs_done`, `corpus_files`, `replayed`) go to `metadata` only.
`FUZZ_DEFAULT_RUNS` (`FUZZ_POLICY_RUNS` in the rules) and `FUZZ_MAX_RUNS` are in `native/src/fuzz.h` and in `rules/fuzz.bzl`; `selftest/files.sh` compares the
two files.

## What stops a crashing input from being deleted

The reproducer of a crash is committed into the corpus and its sha256 into the gate's `R.json`. Deleting the file from the
corpus then fails the merge with `fuzz-regression-missing`, not silently. Without an entry in `R.json` nothing stops the
deletion, so the entry is part of the fix.

## A corpus in a graded product (T135)

- **Where it lives.** In the product, in a directory of the `c_fuzz` package (`parse/corpus/<file>`), every file listed in `corpus`.
  The layout (`product.toml`) must cover the files: a copied `BUCK` that names a file makes it a product file, so a corpus file
  outside `layout.include` is `ungraded-path` (the rule that covers `srcs`). A file that no
  `BUCK` lists is not read by anything, except a seed directory (next point).
- **Seed directories must be named** (#440). A directory of the `c_fuzz`'s package whose name contains `corpus`, or is `seed`
  or `seeds`, at any depth, is a seed directory: every file in it must be listed in `corpus`. Otherwise the run replays the
  named corpus, does not fuzz, and fails (`fail rc=0`; the report says `seeds: N file(s) of a seed directory of this package
  are not in corpus` and names one), which the judge reports as `fuzz-crash` without a reproducer. (A loading error would stop
  the grade in an internal error of a later gate.) Seed files that the target does not pass are lost reach: in the fuzz trial
  of 2026-12-02 a product's 15 targets had 12 such directories and passed none; on 85 runs with planted bugs, 200,000 runs
  found 23 without the seed files and 42 with them. Every `c_fuzz` of a package must list them all, so keep one target per
  package when the seeds differ (canary `fuzz-seeds-unnamed`).
- **A corpus file is data.** It reaches the grading tree like any product file and is replayed by the `fuzz` gate. The other
  checks: `suppressions` scans the added lines of every file as text (so a corpus input that contains `NOLINT`, `-Wno-`, `#line`
  and so on is `forbidden-pattern`, coverable by an approval; no exemption was added) and a file name ending in `.o`, `.a`, `.so`,
  `.profdata` or `.profraw` is `binary-artifact` (name corpus files by hash or by purpose); `structure`, the symbol and
  semantic facts and the mutation generator only read the `srcs` and `headers` of targets, so a corpus file is invisible to them.
- **The budget, by tier** (#440). The budget follows the grade's tier, given to the rules as `-c rigor.fuzz_tier=merge|nightly`
  (`merge` when it is not set):

  | Tier | Target without `runs` | Target with `runs = N` |
  |---|---|---|
  | `merge` (and no tier) | 200,000 runs (`FUZZ_MERGE_RUNS`) | the smaller of N and 200,000 |
  | `nightly` | 2,000,000 runs (`FUZZ_NIGHTLY_RUNS`, also the maximum) | N |

  A merge grade stays cheap (table below); only a nightly verdict releases, and it fuzzes ten times longer. Any other value of
  `rigor.fuzz_tier` is a loading error. `rigor grade --tier` does not set the key yet, so every grade fuzzes at the merge
  budget until the grade passes it (a later change). `runs` is meant for a slow target (table below). The policy's budget still
  decides: what the judge demands is `fuzz_runs` of the module, 200,000 when the policy sets none (`FUZZ_POLICY_RUNS` in
  `rules/fuzz.bzl`, `FUZZ_DEFAULT_RUNS` in `native/src/fuzz.h`), so a policy that demands more than 200,000 fails merge grades
  with `fuzz-short`. A target with `runs` below the demand passes the run and is `fuzz-short` (canary `fuzz-budget-lowered`).
  `selftest/fuzz.sh` checks the budgets of both tiers.
- **The regression list.** The gate owner appends the sha256 of a crashing input to `fuzz-regressions.json` (beside `policy.toml`)
  and the product commits the input into the corpus of the target. As long as the file is listed in `corpus`, it is replayed
  (`replayed` in the gate's metadata); if it is crashing code, the replay stops at it (`fuzz-crash`, phase `replay`, canary
  `fuzz-regression-crashes`); if it is removed, `fuzz-regression-missing` (canary `fuzz-regression-dropped`). Nothing writes the
  list automatically yet.

## Cost of the budget (measured 2026-12-05)

On the farm, one core per run, the gate's fuzz flags; CPU s of the fuzzer (user + system), two passes (the second under heavy
load on the host), the 15 `c_fuzz` targets of one graded product with the seed directories they have:

| Setting | CPU s, all 15 targets | dearest target |
|---|---|---|
| 200,000 runs, no corpus (before #440) | 101-102 | 30-33 |
| 200,000 runs, the seed files (the merge default since #440) | 135-143 | 25-27 |
| 2,000,000 runs, the seed files (the nightly default since #440) | 2,087-2,158 | 699-742 |
| the same under `setarch -R` with `-seed_inputs` (#449 change 3), one pass | 2,156 | 639 |
| the same with the dictionary and value profile (#449 change 8), one pass; the reduction adds 15 CPU s in all, the dictionaries less than 1 | 2,609 | 711 |

2,000,000 runs cost about ten times 200,000. The other targets need 16-283 CPU s for them; with seed files a run is dearer per
execution (longer inputs, more coverage). One target needed 699-742 CPU s, which made it the critical path of a nightly fuzz
gate (about 12 minutes of one core): such a target declares fewer `runs`, down to the policy's budget. A merge grade costs
about 135-143 CPU s, a third more than before #440 because seed files make a run dearer. A run is a cached action, so
the cost is paid again only when the target's sources, dependencies or seeds change. Peak memory was 199-510 MB.

The nightly additions cost about a fifth more (2,609 against 2,156 CPU s, one pass each, 2,000,000 runs). One target is not
comparable: it stops at a crash, after 13 CPU s without value profile and after 237 with it. Without it the additions cost
about 11 % (2,387 against 2,143, the reduction included). Value profile makes some targets dearer per run (up to 2.5 times)
and others cheaper, because the fuzzer then runs other inputs. The dearest target, the critical path, went from 639 to 711
CPU s. A merge grade does not change.
## Limits

- A fixed seed and a fixed budget (200,000 runs at merge and 2,000,000 at nightly by default; seconds to minutes of one core, table below) find **shallow
  bugs only**: what a coverage-guided fuzzer reaches in that many executions. Gating on a time or on coverage would be noise
  (the cost per new bug grows exponentially); the gate looks at crashes only.
- The corpus is the only thing that grows the reach of the fixed budget. The judge does not check that a corpus is any good
  (`fuzz-empty-corpus` is info only).
- `fuzz-harness-no-call` checks that the harness references an exported symbol of the module, not that the call is
  meaningful or reachable from the input.
- Long campaigns on idle farm capacity, storing the next kept corpus automatically, and differential harnesses are a
  later nightly task. The kept corpus is pinned file by file (each named by its sha256), not as one set: a reviewer sees an
  added or removed file in the change that commits it.
- A harness that hands the module only a few bytes of each input still grows the corpus and passes; only a minimum of
  coverage of the module would stop it, and none is measured yet.
- The canaries of this gate are `fuzz-crash`, `fuzz-missing`, `fuzz-vacuous-harness` (`fuzz-harness-no-call`),
  `fuzz-regression-dropped`, `fuzz-regression-crashes`, `fuzz-budget-lowered`, `fuzz-harness-rejects-all`, `fuzz-own-mutator`,
  `fuzz-init-max-len` and `fuzz-asan-defaults`, with the controls `fuzz-green` and `fuzz-corpus-replayed` (`docs/canaries.md`).
