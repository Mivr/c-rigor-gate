# ctest (T003)

Tiny C17 test framework (`ctest/ctest.h`, `ctest/ctest.c`) whose results a test cannot fake.
`c_test` links it automatically (`#include "ctest/ctest.h"`) and defines `<name>_results`.

```c
static void t_add(ctest_t *t) { CHECK_EQ_I64(t, add(2, 3), 5); }
CTEST_SUITE("hello", { "add", t_add })     /* defines main() */
```

Checks: `CHECK`, `CHECK_EQ_I64`, `CHECK_EQ_U64`, `CHECK_EQ_STR` (NUL-terminated, NULL allowed),
`CHECK_EQ_MEM(t, a, alen, b, blen)`. Each executed check is one assertion; a failed check is recorded
(file:line, values) and the test continues. No skip, no expected-failure.

Binary: `<bin> [--seed N] [--out FILE] [--san-log PREFIX --san-report FILE]` (default seed 1, default output stdout;
the two `--san-*` options go together, see "Sanitizer reports"). Exit 0 all passed,
1 some test failed, 2 usage/framework error (bad option, bad or duplicate test name, no tests, I/O error), 3 the farm starved a
test (see "Time limits"; no results are written).
Test and suite names must match `[a-z0-9_]+` (<= 64 chars) and be unique.

## `CHECK_TRAPS(t, expression)` (T128)
Asserts that `expression` stops the process by the trap of `rigor_require` (docs/require.md): `expression` runs in a child
process (a fork of the test process, same process group) and the check passes only if that child **dies by SIGILL**, the
signal of `__builtin_trap()`. It counts as one check. It fails, with a reason that names what happened instead, when

- the expression returns ("the expression returned, it did not trap"),
- the child exits by itself ("the expression exited with status N, it did not trap"),
- it dies by another signal ("the expression died by signal 11 (Segmentation fault), not by the trap"),
- it makes a sanitizer report ("the expression made a sanitizer report instead: <summary>"; the child's log file is taken,
  so the report does not also fail the test twice), or
- it does not die within 3 s ("timeout after 3000 ms, the expression did not trap"; the child is SIGKILLed).

The reason is the first failure of the test: `CHECK_TRAPS(<expression>): <what happened>`. The child gets SIGILL back at its
default action (in `san` the sanitizer runtime would otherwise turn the trap into an exit), keeps the test's resource
limits (`RLIMIT_CORE` is 0, so no core file is left) and runs inside the test's 10 s. The expression is evaluated only in
the child: its side effects never reach the test. A trap **outside** `CHECK_TRAPS` is what it was: the test died by a
signal and fails.

```c
static void t_traps(ctest_t *t) { CHECK_TRAPS(t, table_get(TABLE_CAP)); }   /* one check */
```
Implementation: `ctest/traps.c` (fork, wait with a deadline, judge the status); `ctest_check_traps` in `ctest.c` records
the check. Selftest: `selftest/require.sh`.

## Why a test cannot look green by cheating
Every test runs in a forked child (own process group, stdout redirected to stderr). The test function
returns into framework code that writes one fixed-size report (magic, per-run random nonce, assert count,
failed count, first failure) into an anonymous shared page, then `exit(0)`s. The parent says `pass` only if: the report is
written last (magic set), carries the nonce, `failed == 0`, `asserts >= 1`, and the child exited 0.
Everything else is `fail` with a reason: `exit()`/`_exit()` before returning ("exited without reporting"),
non-zero exit before or after reporting (this is how ASan/LSan/UBSan failures surface), death by signal,
zero checks ("no checks executed"), invalid report, and a fixed **10 s of own time** ("timeout after 10 s";
the process group is SIGKILLed; see "Time limits"). Order is shuffled by `--seed` (splitmix64 Fisher-Yates).

No file descriptor owned by the parent reaches a test: there is no pipe (the report is shared memory) and
the results file is **not opened until every child has finished**; the lines are kept in a fixed 1 MiB
buffer (overflow is a framework error, exit 2) and written once with `O_CLOEXEC`. A test that
`write`/`pwrite`s into every fd 0..255 cannot alter the results (selftest case `fds`).
The actions pass their scripts to the shell as text (`/bin/sh -c TEXT NAME ARGS...`), so no product process can reach them: neither the
runner nor the action's shell holds a file of the action open while a test runs (#542; selftest case `fds/ancestors`, and `selftest/files.sh`
for every rule).

## Output (JSON Lines, one object per test in run order, then the summary)
```
{"id":"<suite>/<name>","status":"pass"|"fail","asserts":N,"reason":""}
{"summary":{"total":N,"passed":M}}
```
`reason` is empty exactly when `status` is `pass`. Strings are JSON-escaped; bytes < 0x20 and >= 0x7f
become `\u00XX`. This is the format the gates `tests-*` parse.

## Sanitizer reports
With `--san-log PREFIX` the parent expects sanitizer logs in `PREFIX.<pid>` (the sanitizers' `log_path`). After each
child ends it reads that child's file, deletes it, normalizes it (`==<pid>==` becomes `==`, every `0x<hex>` becomes
`0x_`, shadow-byte rows and `(BuildId: ...)` are dropped) and then:
- appends `; <kind> at <file>:<line> <function>` to the test's `reason`, where `<function>` is the first symbolized
  frame in the product's own code (a relative path that is not ctest itself; runtime and libc frames are skipped).
  `<kind>` is `AddressSanitizer: <error>`, `UBSan: <runtime error text>`, `LeakSanitizer: detected memory leaks`;
  if no product frame exists it is `<kind>; no frame in product code`. The reason stays under 512 bytes (cut);
- appends the whole normalized log under `== <suite>/<name> ==` to the file given by `--san-report`
  (always written, empty when nothing failed with a report; cut at 1 MiB with a marker).

Examples (`san` mode):
```
exited with status 1 before reporting; AddressSanitizer: heap-buffer-overflow at pkg/t.c:16 t_heap_overflow
exited with status 1 after reporting; LeakSanitizer: detected memory leaks at pkg/t.c:29 t_leak
exited with status 1 before reporting; UBSan: signed integer overflow: 2147483647 + 1 cannot be represented in type 'int' at pkg/t.c:34 t_ub_overflow
```
A log can only add text to a failing test or **turn a pass into a fail** ("sanitizer report in a test that looked
passing"); nothing in it can make a test pass. A missing or forged log changes at most the `reason` of a test that
already fails. In `san`, SIGSEGV/SIGABRT/SIGILL/SIGBUS/SIGFPE are handled by ASan (`handle_*=1`), which prints the
stack and exits with status 1, so such a death reads `exited with status 1 ...; AddressSanitizer: SEGV at ...`
rather than `killed by signal N`. In `release` there is no sanitizer, so a signal death stays `killed by signal N`.

## Time limits (#563)
A test has 10 s of **own time**: the wall time since its fork, less the time it waited for a CPU. Linux keeps that wait per
thread (`run_delay`, the second field of `/proc/<pid>/task/<tid>/schedstat`); every 20 ms the runner takes the longest
wait of the test's threads, and every second (and before it calls a test out of time) it also reads every process the test
started: their longest wait and the processor time they used. Own time is never less than **half that processor time**:
a test whose processes keep each other waiting, such as a parent that waits beside its busy children on one CPU, has a
long wait in every process, and only their processor time shows that it is busy. So a test that keeps k CPUs busy uses its
own time k/2 times as fast as the clock, on an idle worker too: one or two busy threads have the full 10 s, four use them
up in about 5 s of wall time. A test that a loaded worker keeps
waiting does not use its time up; a test that computes, sleeps, blocks or deadlocks does, on every run, and its "timeout
after 10 s" (or "timeout: its own processes used N s of CPU while it waited for one", when half their processor time is
what reached 10 s) is a cached failure like any other. `RLIMIT_CPU` (20 s per test process, below) bounds the processor
time of each process.

The binary's tests have **900 s of own time together**: the sum of the own time of its tests. The test that uses it up fails ("timeout: the binary's tests used 900 s of own time together"), the tests after it
fail without running ("not run: ..."), and the results of the tests before it are kept: a slow suite is the product's
failure, cached like any other.

**The processes of a test** are every process it starts, whatever group or session they move to: the runner is their
subreaper (`PR_SET_CHILD_SUBREAPER`), so a process whose parent ends stays under the runner, which reaps it and keeps its
processor time. After each test the runner kills every process left under it. It finds them at any depth below it with one
walk of `/proc` per read, which keeps up to 65536 processes; on a host with more, it reads each process's parents one by
one instead, which is slower and gives the same result.

Two **farm bounds** in wall time end a run the farm, not the product, is to blame for: 120 s for one test, and 1800 s for
the whole binary while its tests are still within their 900 s. At one of them the runner sums the processor time of the
test's processes (live ones, the children they reaped, and those the runner reaped):
- 20 s or more: the test kept itself waiting, for example with busy processes forked onto one CPU, and it fails as its own
  ("timeout: its own processes used N s of CPU while it waited for one"); the floor of its own time above normally ends
  such a test long before;
- less: the farm starved it. The runner writes no results, prints
  `ctest: farm: SUITE/TEST waited N s for a CPU in M s of wall time; ...` and exits 3, so the build keeps nothing of the run.

On a worker that does not report the wait (no `schedstat`), the runner cannot tell waiting from working: any test that
reaches 10 s there, and a binary that reaches 900 s, is the farm's (exit 3).

Not covered: time blocked on I/O counts as the test's own, so heavy disk use on a contended disk still depends on load;
processor time itself grows a little on a loaded worker, so a test close to the 20 s `RLIMIT_CPU` can come out either way;
the 3 s of `CHECK_TRAPS` (above) is still wall time.

## `<name>_results` (rules/ctest.bzl)
A build action on RE: `<bin> --seed 1 --out results.jsonl`. It succeeds when the binary ran (exit 0 or 1)
and wrote a non-empty file, so failures are in the file; it fails on exit 2, a signal, or no file. On exit 3 (the farm
starved a test) it fails with exit 75 and the runner's `ctest: farm: ...` line: a failed action is not cached, and the grade
reads exit 75 of `ctest_results` as the farm's failure (retried once, then exit 2; docs/validation.md), never as the product's.
Built in `release` and `san` (incompatible in `cov`/`fuzz`). A verdict is cached until an input changes.
The action also declares the pinned `llvm-symbolizer` as an input and sets (identical in every mode, ignored when
there is no sanitizer): `ASAN_SYMBOLIZER_PATH` and `LLVM_SYMBOLIZER_PATH` to it, and, with `$common` =
`symbolize=1:fast_unwind_on_malloc=0:strip_path_prefix=<exec root>/:log_path=<out dir>/sanlog`,
`ASAN_OPTIONS=$common:halt_on_error=1:abort_on_error=0:detect_leaks=1:handle_abort=1:handle_sigill=1:handle_sigbus=1:handle_sigfpe=1`,
`UBSAN_OPTIONS=$common:halt_on_error=1:abort_on_error=0:print_stacktrace=1:exitcode=1`, `LSAN_OPTIONS=$common:...`.
The compile flags (`-fno-sanitize-recover=all`) and these options keep every sanitizer failure fatal; none is weakened.
Every check the gate relies on is also named, at the value the pinned runtime defaults to (#583): for ASan
`detect_stack_use_after_return=1`, `detect_stack_use_after_scope=1`, `detect_odr_violation=2`, the heap, string and
container checks and `exitcode=1`; for LSan the roots it scans (globals, stacks, registers, TLS), but not its own `exitcode`
(23 by default): LSan runs inside ASan here and its leak exit is ASan's `exitcode=1`, the `status 1` above; for MSan and TSan
(`docs/toolchain.md`) what they poison and report (`_ASAN_KEPT`, `_LSAN_KEPT`, `_MSAN_KEPT`, `_TSAN_KEPT` in
`rules/ctest.bzl`). A runtime reads its environment after a binary's own `__asan_default_options` (and the like), so
these values win over any such hook; a product that defines one is the `symbols` error `sanitizer-hook-defined`
(`docs/product-checks.md`).

### `real_stack = True` (#583)
A test that reads the stack a call left behind (a check that a secret was wiped) declares `c_test(..., real_stack =
True)`. Three things change, and nothing else:
- in `release`, the test's own `srcs` are compiled with `-ftrivial-auto-var-init=uninitialized` instead of the hardened
  profile's `zero`, so its probe sees what the call left there. Its deps and the product are compiled as always;
- in `san`, the test runs with `detect_stack_use_after_return=0`, so its frames are on the real stack and not on
  AddressSanitizer's fake stack;
- it has no msan results target: MemorySanitizer reports every read of stack the test did not write. The `tests-msan`
  verdict lists it in `metadata.real_stack` with these settings and `msan: skipped (real_stack)`, and reports it as the
  info `real-stack-test` (fields `target`, the test, and `module`, its package). A package with a `real_stack`
  test and no test that msan runs (every other one is `real_stack` or `msan-not-applicable`) is the error `real-stack-only`
  (field `module`): msan would cover nothing there, so each such package keeps at least one plain test that msan runs.

A threaded `real_stack` test keeps its tsan result. `real_stack` is a parameter of `c_test` only: `c_fuzz`, `c_sim`,
`c_library` and the rest refuse it as an unknown parameter.
In BUCK files `buckfiles` accepts it on `c_test` as a boolean literal only (`bad-argument` why `value` otherwise), like
`threads`.
The second output is `san_report.txt`, available as the sub-target `<name>_results[san_report]` (and materialized
beside `results.jsonl`). It holds no PIDs, addresses or worker paths, so two cold runs are byte-identical.

## `c_fuzz` runs (rules/fuzz.bzl and rules/fuzz_rule.bzl, `fuzz_run`)
The same symbolizer and fatal options (one shared helper, `sanitizer_env_lines` of rules/ctest.bzl) apply to the fuzz action, minus
`log_path` (the report stays on stderr and is filtered). Outputs `report.txt` (`<name>[report]`) and `crash`
(`<name>[crash]`) are declared; see `docs/toolchain.md`, "Fuzz runs".

## Resource limits (T097)
A mutant of a write retry once made a real-directory test write the same bytes forever and filled the RE worker's CAS
temp disk, which broke every lane's builds for hours. Tests may write small real files under `$TMPDIR`, so the
harness bounds what any one test can consume. The limits are set in `ctest_run` (`ctest/ctest.c`) before any test runs, the
same in release, san, cov and every mutant run (a mutant run is the same binary), and `ctest/perf.c` sets the same:

| Limit | Value | Effect |
|---|---|---|
| `RLIMIT_FSIZE` | 64 MiB per file | a write past it fails with `EFBIG` (`SIGXFSZ` is ignored), so the test's own check fails |
| `RLIMIT_CPU` | 20 s per test process (the runner itself: 600 s) | an infinite loop dies by `SIGXCPU` (`killed by signal 24`); twice the 10 s of own time, so two busy threads still pass |
| `RLIMIT_NOFILE` | 256 | a leaking loop of opens fails with `EMFILE` |
| `RLIMIT_CORE` | 0 | no core file |
| scratch quota | 256 MiB (apparent size) and 4096 entries per test | many files, each under 64 MiB, cannot add up |

The scratch quota: the runner makes a private directory `$TMPDIR/ctest.XXXXXX` (`/tmp` if `$TMPDIR` is unset) for each test and
sets `$TMPDIR` to it in the test process; while it waits it measures the directory every 20 ms (`nftw`), kills the test's process
group when it is over the quota (result `fail`, reason `scratch quota exceeded (limit 256 MiB, 4096 entries under $TMPDIR)`), and always
removes the directory afterwards, so a test also starts with an empty `$TMPDIR` and leaves nothing behind. A test that writes
elsewhere (a hard-coded path) is bounded by `RLIMIT_FSIZE` alone. The overshoot is what the disk writes in 20 ms.
A test killed by a limit is a failed test, so a mutant that hits one is `killed-assert` (the check failed) or `killed-crash` (signal or quota), never `unrun`
or an action error. Selftest: `selftest/ctest.sh` package `limits` (write-forever, many files, many entries, descriptors, the limits
themselves) in release and san; `selftest/mutate.sh` module `runaway` (the `left -= w` -> `left += w` mutant).

## Known limits
- A hostile test can still run arbitrary code in its child; the nonce only stops accidental or naive
  forgery of the report, not an attacker who reads the process image. The suppression scan and review
  cover that.
- Tests are isolated by `fork`, so order dependence can only go through the file system or environment;
  `--seed` still catches that.
- The 10 s limit is wall-clock and fixed in `ctest.c`.
