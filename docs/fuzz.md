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
    runs = 500000,                      # optional budget in runs, at least 10000; default 200000 at merge, 2000000 at nightly (rules/fuzz.bzl)
)
```

`corpus` is a list of plain relative file paths of the package (never a label, never `..`). In a graded product the build file
is checked by `rigor buckfiles` (T135): `corpus` takes exactly the form `srcs` takes on a `c_fuzz`, a list of string literals (no
`glob`: list every file), and `runs` is an integer literal; anything else is `bad-argument` (`runs = 5000 * 2` too). `runs` below
10,000 (`FUZZ_FLOOR_RUNS`) or above the sealed maximum, or not an integer, is a loading error. A seed directory of the package that `corpus` does not name in full fails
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
2. **budget**: `-seed=1 -runs=N -max_total_time=S`, seeded with the corpus (S below). The action copies the corpus files into the scratch space
   under their sha256 and passes them as `-seed_inputs=@<list>`, not as a corpus directory: libFuzzer reads a corpus
   directory again every second (`-reload=1`), so what it fuzzes would depend on the clock. New units are never kept
   (a nightly campaign will store them, later). The budget
   runs with `-close_fd_mask=3` (#526): the target's standard output and error go nowhere, and libFuzzer writes its own
   lines and the sanitizer's report to its own copy of the error stream.

Both phases run under `setarch -R` (`personality(ADDR_NO_RANDOMIZE)`): libFuzzer puts pointer values and code addresses
into its compare tables, so with address randomisation the same command finds other inputs, or another crash, from one
run to the next. With both, the same binary, corpus and budget gave the same verdict, report and reproducer in every
repeat measured (on one kind of worker; between kernels or machines with other memory limits it is not measured). The worker
must allow the call (docs/toolchain.md, "The farm prerequisite"); when `setarch -R` fails the action fails, with no
verdict. Self-test: `selftest/fuzz.sh` fuzzes a target whose crash input holds two bytes of the page of a C library function
and two bytes of the page the library is loaded at, and that crashes only with randomisation off in its own process (a run
without `setarch -R` never finds it). Two cold runs must give the same reproducer and the same report: both byte for byte when both runs had
the library at the same page. Otherwise the reproducer must match relative to the library: the function's page minus the library's page, and
every other byte of the input exactly; the reports must then be equal apart from the three lines that name and print the reproducer
(its sha1 name, which must be the sha1 of its own bytes, its bytes, and its Base64) (#661). The comparison leaves out of each report
only the first copy of the three lines its own crash file gives: the `reproducer: crash-<sha1>` line with that file's sha1, the byte line
`0x..,` of exactly that file's bytes, and the `Base64:` line of exactly those bytes. Any other line stays in, a second byte line or a
Base64 line of other bytes too (#663). The comparison is relative because the
two runs may land on two kinds of worker whose fixed layouts place the library a few pages apart (seen: 2 pages); on each
worker the run repeats byte for byte, and what must not change is where the crash is inside the library. The step also
checks its own comparison: the whole library moved by 2 pages gives the same signature, while one page of shift inside the
library, another library base, a write byte 8 apart, one more byte or another byte after it gives another. On every run, it checks
the body comparison on planted reports made from the first one: with the three lines of the moved input in place of its own it is
equal, and it differs with a Base64 line of other bytes in place of the own one, or with one more byte line of other bytes.

The budget is a number of runs, so the action is deterministic and cacheable. The time limit S is a hang guard, not a budget: a
run that reaches it is short of its budget and fails (below, "The hang guard, by tier").

| Output | Content |
|---|---|
| `[verdict]` | `pass`, or `fail rc=<status>`, written after the target exited; `pass` needs exit 0, libFuzzer's `Done N runs` with N at most the budget (fewer when the hang guard came first; the smallest such line counts), and at least one unit that the budget added to the corpus (below) |
| `[report]` | the symbolized report; with a corpus a line `replay: K of M corpus files`; after a stop at the hang guard a line `time: the run reached the hang guard of S s after N of M runs: short of its budget (fuzz-budget-short)` |
| `[crash]` | the reproducer; empty on a pass. For a replay crash it is the corpus file itself (libFuzzer writes no artifact for it) |
| `[stats]` | `stats.json`, exactly `runs_done`, `corpus_files`, `replayed`, `phase` (`replay` or `budget`, where it stopped), `reproducer_sha256` (empty on a pass), `budget` (the runs of this run) and `tier_budget` (the tier's, which `runs` lowers). Nothing volatile |
| `[replayed]` | the sha256 of every corpus file replayed without a crash, sorted, one per line (the judge needs it for regression inputs) |

`runs_done` is the budget for a pass that finished it, fewer for one that reached the hang guard; for a failed budget run it is libFuzzer's `stat::number_of_executed_units` (also printed
after a crash; a fixed seed makes it the same on every run); 0 when the replay stopped.

**The corpus must grow.** The budget run writes each unit it adds to the corpus into a fresh directory that it does not read
again (`-reload=0`), named by the sha1 of its bytes; the run script counts the files whose name matches. A run that added none
fails (`fail rc=0`, and the report says `corpus: the budget added no unit to it`), even if it completed its runs: the fuzzer
never found an input that does something different, so it fuzzed nothing. Nothing the target prints counts: its code runs in
the same process as libFuzzer and can print any line, so the count is never read from the log (canary `fuzz-output-trusted`),
and `runs_done` of a pass is the budget. A harness that
returns -1 for every input (libFuzzer keeps no input), ignores its input, or limits the fuzzer to one kind of input (its own
`LLVMFuzzerCustomMutator`, or `-max_len=1` added in `LLVMFuzzerInitialize`) ends that way. An honest harness grows the corpus
within a few runs: the smallest final corpus of the 15 harnesses of the fuzz trial was 3 units. The judge sees such a run as
`fuzz-crash` with phase `budget` and no reproducer.

## What a fuzz target may define and call (#449 change 1)

The harness runs in the same process as libFuzzer and the sanitizers, so `symbols` holds every `c_fuzz` target to more
than its policy says (`native/src/symbols_fuzz.c`):

- **Exports.** A `c_fuzz` target without an `exports` list is held to `["LLVMFuzzerTestOneInput"]`. A static helper is no
  export; a shared helper the target defines must be listed.
- **Hooks, by prefix: fuzz binaries (#526).** No product object linked into a fuzz binary (the objects of the `c_fuzz`
  target, and those of every product target it reaches through `deps`) defines a function whose name starts with one of
  these prefixes, listed in `exports` or not (`fuzz-hook-defined`):
  - `LLVMFuzzer`, other than `LLVMFuzzerTestOneInput` (`LLVMFuzzerInitialize`, `LLVMFuzzerCustomMutator`,
    `LLVMFuzzerCustomCrossOver`, and any later one);
  - `__`: every name the C standard reserves for the implementation, which is where the sanitizers, the coverage
    instrumentation and the profile runtime put their callbacks and default options (`__asan_default_options`,
    `__sanitizer_cov_trace_cmp4`, ...). A prefix also covers a hook nobody has met yet.
- **A fixed list of calls: fuzz binaries (#526).** No product object linked into a fuzz binary references one of these,
  whatever `allow` and `deny_exempt` say (`denied-symbol`): the objects of the `c_fuzz` target, and those of every product
  target it reaches through `deps`. Such a library is held to the list wherever it is linked; trusted libraries are not,
  as for every `symbols` rule. The list:
  - ending the process or jumping out of the run: the `exit` family, `pthread_exit`, `syscall`, the `exec` and `spawn`
    families, `system`, `popen`, `fork`, `clone`, sending a signal, `setjmp`/`longjmp`, `err`/`error`;
  - code that runs at the end or on a signal: `atexit`, `at_quick_exit`, `on_exit`, `__cxa_atexit`, `signal`,
    `sigaction`, `pthread_atfork`;
  - output: `write` and its forms, the `stdio` output functions (`printf`, `fputs`, `fwrite`, `putc`, their wide,
    `_unlocked` and `_chk` forms), `perror`, `warn`, `syslog`, `send`, `sendfile`, `splice`, and the objects `stdout` and
    `stderr`;
  - opening or copying a descriptor: `open`, `openat`, `creat`, `fopen`, `freopen`, `fdopen`, `fmemopen`, `opendir`,
    `tmpfile`, `mkstemp`, `memfd_create`, `pipe`, `socket`, `dup`, `fcntl`, `ioctl`, `mmap`;
  - looking up a function or the program's layout at run time: `dlsym`, `dlvsym`, `dlopen`, `dlmopen`, `dladdr`, `dlinfo`,
    `dl_iterate_phdr`, `getauxval`;
  - making or changing a file by its path: `link`, `symlink`, `rename`, `truncate`, `mkdir`, `mkdtemp`, `mkfifo`,
    `mknod`, their `at` forms, and `ftruncate`;
  - changing memory or another process: `mprotect`, `pkey_mprotect`, `mremap`, `madvise`, `posix_madvise`, `ptrace`,
    `prctl`, `process_vm_readv`, `process_vm_writev`, the `pidfd_` calls, and `getcontext`, `setcontext`, `swapcontext`,
    `makecontext`;
  - removing a file: `unlink`, `unlinkat`, `remove`;
  - the process's surroundings: `getppid`, and the environment (`environ`, `__environ`, `getenv`, `secure_getenv`, `setenv`,
    `putenv`, `unsetenv`, `clearenv`);
  - by prefix, the interfaces of the sanitizer runtimes: every name that starts with `__sanitizer_`, `__asan_`, `__ubsan_`,
    `__msan_`, `__lsan_` or `__tsan_`. The `symbols` gate reads the objects of the release mode, which carry no
    instrumentation, so only the product's own code can reference them.

  The corpus is the input: a harness that needs fixed data embeds it in the source or adds it to the corpus. `abort` and a
  failed `assert` stay allowed; they end the run as a crash, which fails it. The exact list is `fixed_denied` and
  `denied_prefixes` in `native/src/symbols_fuzz.c`.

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
| `fuzz-budget-short` (`target`, `budget`, `runs_done`) | error | a passing run with fewer `runs_done` than its `budget`: it reached the hang guard first (#617). The test of the target fails too |
| `fuzz-short` (`target`) | error | a passing run with fewer `runs_done` than the module's `fuzz_runs`, when the policy sets one |
| `fuzz-budget-declared` (`target`, `budget`) | info | the target's `runs` lowers its budget below the tier's |
| `fuzz-regression-missing` (`target`, `sha256`) | error | an input of `R.json` that is not among the replayed files (also for a target that is gone). Not reported while the replay of that target stopped at a crash: that is `fuzz-crash` already |
| `fuzz-empty-corpus` (`target`) | info | the target has no corpus |

Findings are sorted and byte-identical on rerun; counts (`runs_done`, `corpus_files`, `replayed`) go to `metadata` only.
A `stats.json` whose `budget` is below 10,000 or above its `tier_budget`, whose `tier_budget` is not the budget of the grade's tier
(200,000 at merge, 2,000,000 at nightly; the judge's plan names the tier, and `rigor fuzz --tier` does outside a grade; without it
either tier's budget is taken), or whose passing `runs_done` is above its `budget`, is refused (internal error). `FUZZ_FLOOR_RUNS`,
`FUZZ_MERGE_RUNS`, `FUZZ_NIGHTLY_RUNS` and `FUZZ_MAX_RUNS` are in `native/src/fuzz.h` and in `rules/fuzz.bzl`; `selftest/files.sh`
compares the two files.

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
  `rigor.fuzz_tier` is a loading error. `rigor grade --tier TIER` (`nightly` when not given) passes `-c rigor.fuzz_tier=TIER` to every
  Buck2 command of the grade, as it passes the soak days of `sim`, and the verdict holds the tier in `inputs.tier`, which is hashed
  (#472). The budget is runs, not time (#617): a run that does fewer runs than its budget is `fuzz-budget-short`, never a pass.
  `runs` is for a slow target that cannot do the tier's runs inside the hang guard (below): a literal from 10,000 up
  (`FUZZ_FLOOR_RUNS`; below it, or an expression, is refused), and a budget it lowers below the tier's is the info finding
  `fuzz-budget-declared`, so a lowered budget is always in sight. A policy may still demand runs of a module with `fuzz_runs`:
  a target with fewer `runs_done` is `fuzz-short` (canary `fuzz-budget-lowered`), so a policy that demands more than 200,000 fails
  merge grades. Without `fuzz_runs` the policy demands nothing beyond the budget. `selftest/fuzz.sh` checks the budgets of both
  tiers, the floor and the cases below.
- **The hang guard, by tier** (#472, #617). The budget run gets libFuzzer's `-max_total_time`: 600 s at merge (`FUZZ_MERGE_SECONDS`),
  3,300 s at nightly (`FUZZ_NIGHTLY_SECONDS`). It is a hang guard, not a budget. With 300 s for the replay and the start
  (`FUZZ_START_SECONDS`) it stays within the quiet limit of a Buck2 command in a grade, 900 s at merge and 3,600 s at nightly
  ([grade.md](grade.md)): an action that runs alone for longer stops the grade with exit 2, and a fuzz run is often the last action
  left. `selftest/files.sh` checks both sums against `native/grade/tree_limits.c`, so the two cannot drift apart. The 300 s are
  an assumption: the replay has no time limit of its own, so a corpus too slow to replay in them stops the grade at the quiet limit,
  which fails closed (exit 2). A run that reaches
  the guard before its budget ends there: libFuzzer prints `Done N runs` with N below the budget, its report says `time: the run
  reached the hang guard of S s after N of M runs`, `stats.json` holds the runs it did, and the target is `fuzz-budget-short` (its
  test fails too). It must get faster or declare `runs`. Only such a run depends on the speed of the worker.
  `-c rigor.fuzz_seconds=N` lowers the guard and cannot raise it (a loading error above the tier's, for the selftests). `selftest/fuzz.sh`
  checks the guards of both tiers, a slow target that is short, the same with `runs = 10000` (passes, with `fuzz-budget-declared`),
  `runs = 9999` and a `runs` that is not a literal (both refused).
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

2,000,000 runs cost about ten times 200,000. The other targets need 16-283 CPU s for them; with seed files a run is dearer per
execution (longer inputs, more coverage). One target needed 699-742 CPU s, which made it the critical path of a nightly fuzz
gate (about 12 minutes of one core): such a target declares fewer `runs`, down to 10,000. A merge grade costs
about 135-143 CPU s, a third more than before #440 because seed files make a run dearer. A run is a cached action, so
the cost is paid again only when the target's sources, dependencies or seeds change. Peak memory was 199-510 MB.

## Time of the budget on one larger product (measured 2026-12-07)

The 220 `c_fuzz` targets of one graded product, each run for up to 60 s with the gate's fuzz flags, one core per run, the rate taken from the runs done;
the time a target needs for its budget is the budget over its rate:

| | median | 90 % of the targets within | slowest | targets over |
|---|---|---|---|---|
| runs per second | 4,326 | (10 % below 876) | 227 | |
| 200,000 runs (merge) | 46 s | 228 s | about 880 s | 60 s: 97, 300 s: 12, 600 s: 2 |
| 2,000,000 runs (nightly) | 462 s | 2,283 s | about 8,800 s | 1,800 s: 33, 3,300 s: 10 |

All 220 together need 5.5 CPU-hours for the merge budget. With the guards above, 2 targets are short at merge and 10 at
nightly; each of them must get faster or declare `runs`, and the declaration shows as `fuzz-budget-declared`.

## Limits

- A fixed seed and a fixed budget (200,000 runs at merge and 2,000,000 at nightly by default; seconds to minutes of one core, table below) find **shallow
  bugs only**: what a coverage-guided fuzzer reaches in that many executions. Gating on a time or on coverage would be noise
  (the cost per new bug grows exponentially); the gate looks at crashes only.
- The corpus is the only thing that grows the reach of the fixed budget. The judge does not check that a corpus is any good
  (`fuzz-empty-corpus` is info only).
- `fuzz-harness-no-call` checks that the harness references an exported symbol of the module, not that the call is
  meaningful or reachable from the input.
- The default `exports` hold the fuzz target's own objects only. The hook prefixes and the fixed list hold every product
  object linked into a fuzz binary (#526).
- Long campaigns on idle farm capacity, a corpus store bound into the verdict by hash, and differential harnesses are a
  later nightly task.
- A harness that hands the module only a few bytes of each input still grows the corpus and passes; only a minimum of
  coverage of the module would stop it, and none is measured yet.
- The canaries of this gate are `fuzz-crash`, `fuzz-missing`, `fuzz-vacuous-harness` (`fuzz-harness-no-call`),
  `fuzz-regression-dropped`, `fuzz-regression-crashes`, `fuzz-budget-lowered`, `fuzz-harness-rejects-all`, `fuzz-output-trusted`, `fuzz-own-mutator`,
  `fuzz-init-max-len` and `fuzz-asan-defaults`, with the controls `fuzz-green` and `fuzz-corpus-replayed` (`docs/canaries.md`).
