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
2. **budget**: `-seed=1 -runs=N -max_total_time=S`, seeded with the corpus (S below). The action copies the corpus files into the scratch space
   under their sha256 and passes them as `-seed_inputs=@<list>`, not as a corpus directory: libFuzzer reads a corpus
   directory again every second (`-reload=1`), so what it fuzzes would depend on the clock. New units are never kept
   (a nightly campaign will store them, later). The budget
   runs with `-close_fd_mask=3` (#526): the target's standard output and error go nowhere, and libFuzzer writes its own
   lines and the sanitizer's report to its own copy of the error stream.

Both phases run with the fixed address layout (`personality(ADDR_NO_RANDOMIZE)`, set by the supervisor for each process): libFuzzer puts pointer values and code addresses
into its compare tables, so with address randomisation the same command finds other inputs, or another crash, from one
run to the next. With both, the same binary, corpus and budget gave the same verdict, report and reproducer in every
repeat measured (on one kind of worker; between kernels or machines with other memory limits it is not measured). The worker
must allow the call (docs/toolchain.md, "The farm prerequisite"); when it fails the supervisor writes its "unavailable"
line in place of the results, and the judge stops with exit 2, the farm's failure, not the product's. Self-test: `selftest/fuzz.sh` fuzzes a target whose crash input holds two bytes of the C library's load
address; two cold runs must give the same reproducer.

The budget is a number of runs, so the action is deterministic and cacheable. The time limit S only stops a run that would
outlast the grade (below, "The time limit, by tier"); such a run is the one case where the result depends on the worker's speed.

| Output | Content |
|---|---|
| `[verdict]` | `pass`, or `fail rc=<status>`, written after the target exited; `pass` needs exit 0, the supervisor's count of the runs, N at most the budget (fewer when the time limit came first), and at least one unit that the budget added to the corpus and that reaches code of the product an empty input does not (below) |
| `[report]` | the symbolized report; with a corpus a line `replay: K of M corpus files`; after a stop on time a line `time: the budget stopped at the limit of S s after N of M runs` |
| `[crash]` | the reproducer; empty on a pass. For a replay crash it is the corpus file itself (libFuzzer writes no artifact for it) |
| `[stats]` | `stats.json`, exactly `runs_done`, `corpus_files`, `replayed`, `phase` (`replay` or `budget`, where it stopped), `reproducer_sha256` (empty on a pass), and `timeout` (only `true`, only when a unit ran past 60 s of its own time, #566). Nothing volatile |
| `[replayed]` | the sha256 of every corpus file replayed without a crash, sorted, one per line (the judge needs it for regression inputs) |

`runs_done` is the supervisor's count of the runs of the budget, for a pass and for a failed budget run (a fixed seed makes it
the same on every run); 0 when the replay stopped, or when the run ended before it could be counted.

**The corpus must grow.** The budget run writes each unit it adds to the corpus into a fresh directory that it does not read
again (`-reload=0`), named by the sha1 of its bytes; the supervisor counts the regular files with one link whose name matches. A run that added none
fails (`fail rc=0`, and the report says `corpus: the budget added no unit to it`), even if it completed its runs: the fuzzer
never found an input that does something different, so it fuzzed nothing. Nothing the target prints counts: its code runs in
the same process as libFuzzer and can print any line, so the count is never read from the log (canary `fuzz-output-trusted`),
and `runs_done` is the supervisor's own count. A harness that
returns -1 for every input (libFuzzer keeps no input), ignores its input, or limits the fuzzer to one kind of input (its own
`LLVMFuzzerCustomMutator`, or `-max_len=1` added in `LLVMFuzzerInitialize`) ends that way. An honest harness grows the corpus
within a few runs: the smallest final corpus of the 15 harnesses of the fuzz trial was 3 units. The judge sees such a run as
`fuzz-crash` with phase `budget` and no reproducer.

**A grown unit must reach the product's code (#572).** Growth alone is not enough: a unit counts only if it reaches code of the
product that an empty input does not. After a clean budget, the supervisor replays an empty input 256 times in one process
(as often as a batch, so that code a process reaches by repetition alone, such as a counter's second branch, is the empty
input's too) and then the grown units, in batches of 256 per process, each process under `native/isolate` with the supervisor as its tracer. It reads the
instrumented blocks from the binary file (the compiler's PC table, `__sancov_pcs`), keeps those inside the binary's code,
drops those the pinned `llvm-symbolizer` places in the harness's own source files (the `srcs` of the `c_fuzz`), and places a
one-shot breakpoint at each; a process the target forks and a thread it starts are traced as well. The run passes only if
some grown unit reaches a block the empty input did not. Every batch runs, and the action's `reached` output lists, one per
line, the source files of the blocks that grown units reach and the empty input does not. With none it fails
(`fail rc=0`, and the report says `corpus: no unit the budget added reaches code of the product that an empty input does
not`), which the judge sees as `fuzz-crash` with no reproducer: a harness whose own code grows the corpus while it hands the
product the same input every time ends that way (canary `fuzz-growth-in-harness`). The replay shares the action's wall limit
(below); a tracer that cannot attach gives the "unavailable" line. `fuzz_test` holds each rule with a fixture: a PC entry
outside the code, one at the harness's code, a block reached only in a forked process and one reached only by a thread.

The judge reads that list (#572). If no file in it belongs to a product module, the run grew only through test code and
the judge reports `fuzz-growth-test-only`. A file belongs to a module when it is the package path of one of the module's
units. A module is test code by the same rule `layering` and `symbols` use: a `c_test` or `c_fuzz` target, a module of the
contract's `[testkit]`, or a fixture library (a `c_library` whose units are all under a `tests/` directory). A file that
no module owns, such as a header, counts as product code.

## The supervisor (#564)

Fuzz runs under a gate-built supervisor that counts runs and decides the result itself. The command of the run action is
`fuzz_supervise` (`native/fuzz`), a gate tool with no product code linked; the run script only copies its results and formats the
report.

- **Each fuzz process runs under `native/isolate`** (docs/isolate.md): writes only to its own scratch directory, no reach
  into other processes, no second exec, and every process it started is gone before any result is written. The corpus
  copies, the seed list and the results are the supervisor's, outside that directory; the process may read the corpus
  copies and the seed list (the isolate's `readable` list) and nothing else of the supervisor's.
- **The supervisor counts the runs itself**, from outside the target: it traces the fuzz process and counts every call of
  `LLVMFuzzerTestOneInput` that comes from libFuzzer's own runner, until libFuzzer's exit callback runs. Then it lets the
  process go, and the count is fixed; at that point it also reads libFuzzer's own count of runs, and `runs_done` is the lower of
  the two (without that reading, as when libFuzzer's budget option is not the budget, a run that did not crash counts 0 runs, so it
  is short of its budget). `replayed` is the number of seeds the
  supervisor itself replayed, one process each; nothing the run prints changes either number. A pass needs the whole
  budget counted (or the time limit reached), and the process must end within 60 s after it.
  A binary without these functions of the pinned libFuzzer gives the "unavailable" line
  (`"why":"symbols"`) and judge exit 2, never a verdict. The harness may not name libFuzzer's or the sanitizer's own
  functions (rule `symbols`). LeakSanitizer's check after each unit cannot run in a traced process, so the supervisor
  keeps the first 8 distinct units that reach that check and runs each alone after the budget, traced the same way; a
  leak there fails the run with that unit as the reproducer. libFuzzer calls `LLVMFuzzerTestOneInput` from one thread, one call at a time, and only
  from its runner; the supervisor traps the return from each call too, and a call while another is open, from another
  thread or from anywhere else fails the run: `stats.json` has `"tamper": true` and the judge reports `fuzz-tamper`. A
  counted call must also come down libFuzzer's own calls from `main`: at each call the supervisor walks the frames, and
  each return address must follow a direct call, in a function of libFuzzer, of the frame's function, up to `main`,
  which libc calls. A call that any other code made is tampering too. The sanitizer's controls (`__lsan_disable`,
  `__lsan_enable`, `__lsan_ignore_object`, the root regions, `__sanitizer_install_malloc_and_free_hooks`, the death and
  report callbacks, the report path) are traced as well: a call that does not come from libFuzzer, or that turns the
  leak checker off outside libFuzzer's leak recheck, is tampering.
- **The leak checker's state is read from outside.** At each counted call and at libFuzzer's exit callback the
  supervisor reads, at the addresses of the pinned runtime's symbols, every thread's leak-checker disable counter, the
  list of root regions and the allocation hook slots. A disable counter other than libFuzzer's own leak recheck sets, a
  root region, or a hook that is not libFuzzer's is tampering.
- **The leak verdict at the exit is the gate's own.** At libFuzzer's exit callback the supervisor first stops every other
  thread of the process (a thread it cannot stop ends the run); only then does it read and clear the leak checker's
  state. It blocks all signals, holds the other threads in a loop that never ends and keeps their registers (their
  stacks and registers are still scanned; each one's registers and signal mask are read back before it is let go, or the
  run ends), and only then lets the trapped thread run LeakSanitizer's check and exit with
  a code that says what it found; no code of the target runs after that point. Only that code, in a process where the
  supervisor set it up, counts: a process that ends any other way, for example before the exit callback, has no leak
  verdict and fails (`fail rc=71`, note "the run ended without the gate's own leak check"); a leak fails with `rc=23`.
  Before that check the supervisor sets every thread's disable counter to 0 and empties the root regions, and the process
  clears the mark the allocator keeps on each live block that tells the leak checker to skip it, so a block allocated
  while the checker was off is checked like any other. The kept units' leak replays end the same way.
  The sanitizers run with the gate's options and no suppressions file; the harness may not define the sanitizers' default
  options or suppressions (rule `symbols`, `fuzz-hook-defined`).
- **Known limits of in-process checks.** The checks above read the state at call boundaries and the frames at one
  moment, inside a process the harness shares. A frame chain built to match libFuzzer's own is outside what they see.
  Nothing the target prints counts: a harness that prints libFuzzer's lines for a finished budget and ends the run early is `fuzz-short` (canary
  `fuzz-forged-finish`).
- **No exec after the target's own:** the sanitizers run with `symbolize=0`, and the supervisor symbolizes the report after
  the run with the pinned `llvm-symbolizer`, in the format the sanitizer would have printed.
- **Time:** the whole action, replay and budget, has one wall limit of the supervisor: the tier's seconds plus 240 s (840 s at
  merge, 2,940 s at nightly), under the quiet limit of a grade (900 s and 3,600 s). Reaching it is the farm's failure: the
  action exits 75 and has no result, never a grade internal-error.
- **A unit that runs too long** (#566): the supervisor's own-time watch is the only unit timeout. It counts a unit's own
  time: the time on the clock less the longest time any of its threads waited for a processor (`run_delay` in
  `/proc/<pid>/task/<tid>/schedstat`), so time the unit spends blocked counts and time it spends waiting for the farm
  does not. A unit that starts processes of its own can make its first one wait for them, so the processor time of all its
  processes together counts too, at half: its own time is the larger of the two, read at each tick while it runs. In the
  budget, a call of `LLVMFuzzerTestOneInput` that has not returned after 60 s of its own time is the product's at once:
  the run fails, `stats.json` has `"timeout": true`, the report says `timeout: a unit ran past the limit of 60 s; in the
  budget it ran N s of its own time`, the unit is the reproducer when it could be read, and the judge reports
  `fuzz-timeout` (in place of `fuzz-crash`). In a replay, a run past 60 s of its own time is the same (`in a replay it
  ran N s`). A unit that only waits for a processor never reaches 60 s of its own time: the action's wall limit ends
  it, the farm's failure (exit 75, nothing kept).
  libFuzzer's own timer is set past the action's wall limit (`-timeout` of the tier's seconds plus 300 s), in the budget
  and in replays, so it never fires: it measures time on the clock, which load stretches, and it runs on a 31 s period,
  so two timers at 60 s raced and the verdict of a unit that blocked depended on which came first. With one timer it
  does not. An exit with libFuzzer's timeout code that the watch did not cause is the gate's internal fault (exit 2).
  `selftest/fuzz.sh` holds the watch with a target that never ends and one that blocks once; `fuzz_test` holds the own
  time with a unit that sleeps, one that ends at once, one starved by seven busy loops on its processor (not over, and in
  the budget it runs to the wall limit), libFuzzer's timeout exit (internal fault), and one whose eight busy processes
  share one processor, with and without seven other busy loops there; that one must be over before its processes
  together pass three times the limit of processor time, a bound that load cannot move.
- **A set-up failure** (no Landlock, a refused filter) gives the "unavailable" line (`"why":"isolate"`) and judge exit 2.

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
    `__sanitizer_cov_trace_cmp4`, ...). A prefix also covers a hook nobody has met yet;
  - `_ZN6fuzzer`: libFuzzer's own functions and data (its namespace `fuzzer`), which the supervisor traces (#564).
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
    instrumentation, so only the product's own code can reference them;
  - libFuzzer itself: `LLVMFuzzerRunDriver`, and by prefix every name in its namespace `fuzzer` (`_ZN6fuzzer`). The
    supervisor counts the runs at libFuzzer's call of the entry point and stops at its exit callback (#564), so the
    product may not reach into them.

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
| `fuzz-timeout` (the keys of `fuzz-crash`) | error | the run failed on a unit that ran past 60 s of its own time (`"timeout": true` in `stats.json`, #566); the unit is the reproducer |
| `fuzz-not-run` (`target`) | error | a required target without results |
| `fuzz-short` (`target`) | error | a passing run with fewer `runs_done` than its budget |
| `fuzz-growth-test-only` (`target`, `files`) | error | a passing run whose grown units reach new code only in test modules (`files`: the reached list) |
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
  `rigor.fuzz_tier` is a loading error. `rigor grade --tier TIER` (`nightly` when not given) passes `-c rigor.fuzz_tier=TIER` to every
  Buck2 command of the grade, as it passes the soak days of `sim`, and the verdict holds the tier in `inputs.tier`, which is hashed
  (#472). `runs` is meant for a slow target (table below). The policy's budget still
  decides: what the judge demands is `fuzz_runs` of the module, 200,000 when the policy sets none (`FUZZ_POLICY_RUNS` in
  `rules/fuzz.bzl`, `FUZZ_DEFAULT_RUNS` in `native/src/fuzz.h`), so a policy that demands more than 200,000 fails merge grades
  with `fuzz-short`. A target with `runs` below the demand passes the run and is `fuzz-short` (canary `fuzz-budget-lowered`).
  `selftest/fuzz.sh` checks the budgets of both tiers.
- **The time limit, by tier** (#472). The budget run gets libFuzzer's `-max_total_time`: 600 s at merge (`FUZZ_MERGE_SECONDS`),
  2,700 s at nightly (`FUZZ_NIGHTLY_SECONDS`). That is well under the quiet limit of a Buck2 command in a grade, 900 s at merge and
  3,600 s at nightly ([grade.md](grade.md)): an action that runs alone for longer stops the grade with exit 2, and a fuzz run is
  often the last action left. A run that reaches the limit before its budget ends there: libFuzzer prints `Done N runs` with N below
  the budget, the run passes if nothing else failed, its report says `time: the budget stopped at the limit of S s after N of M runs`,
  and `stats.json` holds the runs it did. The judge holds those against what the policy demands, as for a target that declares
  fewer `runs`: at or above the module's `fuzz_runs` (200,000 when unset) the target passes, below it is `fuzz-short`. At merge the
  budget, 200,000 runs, is also the default demand, so a merge run that stops on time is `fuzz-short`; a nightly run that stops after 200,000 runs passes.
  Only a run that stops on time depends on the speed of the worker; a run that finishes its budget is as before.
  `-c rigor.fuzz_seconds=N` lowers the limit and cannot raise it (a loading error above the tier's, for the selftests). `selftest/fuzz.sh`
  checks the limits of both tiers and a slow target that stops on time.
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
gate (about 12 minutes of one core): such a target declares fewer `runs`, down to the policy's budget. A merge grade costs
about 135-143 CPU s, a third more than before #440 because seed files make a run dearer. A run is a cached action, so
the cost is paid again only when the target's sources, dependencies or seeds change. Peak memory was 199-510 MB.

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
