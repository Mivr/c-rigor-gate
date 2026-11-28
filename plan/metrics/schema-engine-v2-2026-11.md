# Schema mutation engine, finished (T142): measurements against v1 (2026-11-28)

v1 (`c_mutants`) against the finished schema engine (`c_mutants_schema`, `docs/mutate-schema.md`, defaults: batches of 16,
`confirm = "crashes"`, stop at the first failed check) on the five modules T124 measured.

**Verdict: no-go for wiring it into `rigor grade` as it stands. The mechanism is correct and it is faster, but by 1.4x, not
by the factor the plan needs.** Against a v1 without the process leak the five modules cost 1,316 action-seconds with
v1 and 946 with the schema engine (1.07x to 2.1x per module); with every final class equal to v1's (1,789 of 1,789). What
is left is not the schema's work: 29% of its time is the standalone compile of every mutant, which it keeps, and 42% is
the v1 path for the mutants it must hand back, mostly mutants that hang. "What the numbers say" has the two changes that
would move it, both decisions about what a verdict means, not engineering.

## How it was measured, and what that limits

* **Not on the farm, and not with the pinned Buck2.** The pinned client (`tools/buck2.version`) is not installed in the
  cloud VM this task ran in and matches no public release, so, with the owner's agreement, everything here was built
  with the upstream release `2026-11-01` (sha256 `7d514524...`), `.buckconfig.cache-only` (local execution) and
  `--no-remote-cache` (no lookups, no uploads), on a 4-core, 15 GB VM. `tools/buck2` was never used and never changed.
  The orchestrator's farm run is the evidence; these numbers are a contributor's.
* **Tree.** `Mivr/business-apps` at `1cbc7af` (2026-11-23) with this branch as its `gate` cell, one generated package
  (`schema_measure.py package`: for each module a `c_mutants` and a `c_mutants_schema` target over the module's own
  tests and their link closure, as `rigor grade` forms them). `lib/fmt/jpull` is measured **without** its three
  `diff_corpus_*_test`s: at that commit they do not compile under main's hardened release profile (stack frame 520 > 512).
* **Cold.** Every cell is the first build of a target of its own name (a target's actions are its own), after the
  module and its tests were built. Each cell was built **once**.
* **"Action s"** is the sum of the wall time of the executed actions, from the Buck2 event log
  (`schema_measure.py stats`). Up to four actions run at once on four cores and a v1 run action starts a multi-threaded
  linker, so these seconds include contention: the same 54 compile actions of `lk/audit` took 114 s inside v1's build in
  round A and 42 s inside the schema's. Treat differences under about 20% as noise. The event log has no CPU seconds.
* **The stage split.** The schema engine's runs are timed by its own runtime (`[timing]`). v1's `mutant_run` actions
  hold link and run together, so their commands were run again with timers around what `tool.py` does
  (`schema_measure.py v1-split`, two at a time): links, runs, and the runs it stopped at its limit.
* **Which v1.** T141 had not merged (main `b100f9c`). **Round A** is the checkout's v1: the leak (a timed-out run
  leaves its test process spinning for up to 20 CPU-seconds) and the 5 s wall-clock minimum. **Round C** is v1 with a
  **stand-in** for T141 in a scratch copy of `tool.py` only: CPU limit `clamp(20 x baseline CPU, 0.5 s, 180 s)` over
  the run's whole session, backstop `max(4 x limit, 30 s)`, every process of the session killed. It is **not T141's
  code**; it is what the task brief says T141 does, written to have something fair to compare with. No class of any of
  the 1,789 mutants v1 runs in the five modules differs between the two v1s. The schema engine's confirm runs go
  through the same `tool.py`, so they change with it. (A first stand-in waited for zombies after each timeout and made
  v1 slower; that round, B, is discarded.)

## Round C: against a v1 without the leak (the fair comparison)

| Module | Engine | Actions executed | Action s | Build wall s | v1 / schema (action s) |
|---|---|---:|---:|---:|---:|
| `lib/ds/fmap` | v1 | 41 | 167 | 65 | |
| | schema | 52 | 156 | 67 | 1.07 |
| `lib/fmt/jpull` | v1 | 90 | 276 | 74 | |
| | schema | 115 | 197 | 72 | 1.40 |
| `relay/frame` | v1 | 50 | 82 | 22 | |
| | schema | 64 | 47 | 19 | 1.75 |
| `lk/audit` | v1 | 107 | 165 | 44 | |
| | schema | 130 | 80 | 24 | 2.08 |
| `lib/io/posix_fs` | v1 | 148 | 626 | 205 | |
| | schema | 179 | 467 | 171 | 1.34 |
| **all five** | v1 | 436 | 1316 | 410 | |
| | schema | 540 | 946 | 352 | 1.39 |

### Seconds per stage

| Module | Engine | mutant compile (-O2, -O0) | schema compile | link | run | of which timeouts | confirm (v1 path) | other |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `lib/ds/fmap` | v1 | 21 | - | 9 (293 links) | 121 (293 runs) | 105 (64) | - | 1 |
| | schema | 22 | 0.3 | 0.2 (4 links) | 29 (194 mutant runs 23 s, 23 baseline runs 3 s) | 13 (23) | 102 (2 actions) | 1 |
| `lib/fmt/jpull` | v1 | 64 | - | 47 (1583 links) | 130 (1583 runs) | 11 (8) | - | 2 |
| | schema | 62 | 0.5 | 0.4 (11 links) | 101 (697 mutant runs 76 s, 166 baseline runs 16 s) | 13 (7) | 30 (2 actions) | 3 |
| `relay/frame` | v1 | 20 | - | 21 (617 links) | 39 (617 runs) | 0 (0) | - | 1 |
| | schema | 19 | 0.3 | 0.2 (6 links) | 25 (214 mutant runs 20 s, 19 baseline runs 2 s) | 0 (0) | 2 (1 actions) | 1 |
| `lk/audit` | v1 | 46 | - | 58 (1774 links) | 71 (1774 runs) | 1 (1) | - | 2 |
| | schema | 45 | 0.7 | 0.3 (10 links) | 22 (603 mutant runs 14 s, 101 baseline runs 2 s) | 0 (0) | 9 (2 actions) | 2 |
| `lib/io/posix_fs` | v1 | 122 | - | 94 (2970 links) | 352 (2970 runs) | 196 (275) | - | 3 |
| | schema | 128 | 1.2 | 0.5 (13 links) | 80 (989 mutant runs 57 s, 225 baseline runs 11 s) | 20 (36) | 255 (4 actions) | 3 |

v1's link, run and timeout columns are from the replay (they sum to less than the `mutant_run` actions of the build,
1,035 s for the five modules, which also hold Python start-up, scratch directories and contention). Sums over the five
modules:

| | v1 | schema |
|---|---:|---:|
| mutant compile (`-O2`, and `-O0` for candidates) | 272 s | 277 s |
| schema compile | - | 3 s |
| link | 229 s (7,237 links) | 2 s (44 links) |
| runs | 713 s (7,237 runs) | 258 s (2,697 mutant runs, 534 baseline runs: 35 s) |
| of which stopped at a limit | 313 s (348 runs) | 46 s (66 runs) |
| confirm through the v1 path | - | 397 s (11 actions) |

### Mutants, runs and classes

| Module | Listed | v1 runs | In a schema | Not in a schema | Schema runs made | Unreached pairs | Skipped after a kill | Left to v1 after a limit | Sent through the v1 path (cause) | v1-path runs | Final classes | Agree with v1 | Schema runs alone agree |
|---|---:|---:|---:|---|---:|---:|---:|---:|---|---:|---|---|---|
| `lib/ds/fmap` | 196 | 166 | 166 | none | 194 | 3 | 398 | 69 | 26 crash-only | 90 | 148 killed-assert, 18 killed-crash | 166 of 166 | 158 of 166 |
| `lib/fmt/jpull` | 448 | 394 | 394 | none | 697 | 639 | 2934 | 64 | 14 crash-only, 5 survived | 160 | 381 killed-assert, 8 killed-crash, 5 survived | 394 of 394 | 388 of 394 |
| `relay/frame` | 246 | 214 | 214 | none | 214 | 348 | 722 | 0 | 2 crash-only, 1 survived | 18 | 211 killed-assert, 2 killed-crash, 1 survived | 214 of 214 | 214 of 214 |
| `lk/audit` | 496 | 449 | 440 | 9 constant-context | 603 | 949 | 2848 | 0 | 9 crash-only, 9 not-in-schema | 114 | 442 killed-assert, 7 killed-crash | 449 of 449 | 438 of 440 |
| `lib/io/posix_fs` | 679 | 566 | 566 | none | 989 | 1116 | 4857 | 396 | 48 crash-only, 9 survived | 737 | 510 killed-assert, 47 killed-crash, 9 survived | 566 of 566 | 565 of 566 |

## Round A: against the checkout's v1 (leak, 5 s minimum)

| Module | Engine | Actions executed | Action s | Build wall s | v1 / schema (action s) |
|---|---|---:|---:|---:|---:|
| `lib/ds/fmap` | v1 | 41 | 919 | 414 | |
| | schema | 52 | 492 | 242 | 1.87 |
| `lib/fmt/jpull` | v1 | 90 | 309 | 87 | |
| | schema | 115 | 214 | 94 | 1.45 |
| `relay/frame` | v1 | 50 | 68 | 20 | |
| | schema | 64 | 47 | 18 | 1.44 |
| `lk/audit` | v1 | 107 | 238 | 64 | |
| | schema | 130 | 75 | 23 | 3.19 |
| `lib/io/posix_fs` | v1 | 148 | 5100 | 1452 | |
| | schema | 179 | 2652 | 1162 | 1.92 |
| **all five** | v1 | 436 | 6635 | 2038 | |
| | schema | 540 | 3479 | 1539 | 1.91 |

| Module | Engine | mutant compile (-O2, -O0) | schema compile | link | run | of which timeouts | confirm (v1 path) | other |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `lib/ds/fmap` | v1 | 16 | - | in run | 901 (12 actions, links included) | not split | - | 1 |
| | schema | 20 | 0.2 | 0.1 (4 links) | 29 (194 mutant runs 23 s, 23 baseline runs 3 s) | 13 (23) | 440 (2 actions) | 2 |
| `lib/fmt/jpull` | v1 | 48 | - | in run | 259 (33 actions, links included) | not split | - | 2 |
| | schema | 57 | 0.5 | 0.3 (11 links) | 94 (697 mutant runs 69 s, 166 baseline runs 15 s) | 12 (6) | 60 (2 actions) | 2 |
| `relay/frame` | v1 | 15 | - | in run | 52 (17 actions, links included) | not split | - | 1 |
| | schema | 21 | 0.2 | 0.2 (6 links) | 23 (214 mutant runs 18 s, 19 baseline runs 2 s) | 0 (0) | 2 (1 actions) | 1 |
| `lk/audit` | v1 | 114 | - | in run | 121 (36 actions, links included) | not split | - | 3 |
| | schema | 42 | 0.6 | 0.3 (10 links) | 23 (603 mutant runs 14 s, 101 baseline runs 2 s) | 0 (0) | 8 (2 actions) | 2 |
| `lib/io/posix_fs` | v1 | 95 | - | in run | 4990 (46 actions, links included) | not split | - | 15 |
| | schema | 115 | 1.1 | 0.6 (13 links) | 79 (989 mutant runs 57 s, 225 baseline runs 11 s) | 20 (36) | 2442 (4 actions) | 14 |

Here both engines are measuring v1's defect. v1's leaked test processes pile up (load average 35 on four cores during
`lib/ds/fmap`, 164 during `lib/io/posix_fs`), wall-clock limits then fire on runs that are merely starved, and those leak
too. The schema engine's own stages are the same as in round C (255 s of compiles, 247 s of runs); the 2,953 s of confirm
are 99 mutants going through that v1. The ratio of this round says how bad the leak is, not how good the engine is.

## Class disagreements

**Final classes: none.** 1,789 mutants compared (every mutant v1 runs, in both rounds), 1,789 agree. No mutant was lost:
every v1-run mutant has a class in the schema report, every baseline was reproduced in its reach run and in each of the
kill actions' own unmutated runs, no reach mismatch.

**The schema runs alone** (before the v1 path) disagree on 17 of 1,780 mutants in a schema, all `killed-assert` in v1 and
`killed-crash` in the schema's runs, all corrected by confirm. By mutant id (round C; round A lacks only `05d4ffc7`):

| Module | Id | Where | Operator | Why |
|---|---|---|---|---|
| `lk/audit` | `967cb66aafb807c0` | `parse.c:31` | function-body | crash against failed check (T124's flip) |
| | `be751debc5c40e77` | `parse.c:101` | relational | crash against failed check (T124's flip) |
| `lib/ds/fmap` | `73a27f28147fabd5` | `fmap.c:76` | arithmetic | stopped at a limit, left to v1 |
| | `1b0145d64357c641` | `fmap.c:102` | arithmetic | stopped at a limit, left to v1 (T124's flip, then a crash) |
| | `149a76fceb3bef43` | `fmap.c:141` | arithmetic | stopped at a limit, left to v1 |
| | `733a8af44deb2fbb`, `8fe4b91679cf0a0d`, `c4f5845a8715f02e` | `fmap.c:161` | arithmetic | stopped at a limit, left to v1 |
| | `e1faad199e3f61df`, `3576580da7f3bd10` | `fmap.c:161` | integer-literal | stopped at a limit, left to v1 |
| `lib/fmt/jpull` | `64ef03144fbccf5a` | `jpull.c:45` | function-body | stopped at a limit, left to v1 |
| | `893cbe0f8c961be2` | `jpull.c:112` | condition | stopped at a limit, left to v1 |
| | `2f665b6a33267b47` | `jpull.c:266` | function-body | stopped at a limit, left to v1 |
| | `7147af1b4deb1c83` | `jpull.c:283` | return-value | stopped at a limit, left to v1 |
| | `05d4ffc7cfd5f3eb` | `jpull.c:287` | condition | stopped at a limit, left to v1 |
| | `63e8b34773a7305a` | `jpull.c:361` | return-value | stopped at a limit, left to v1 |
| `lib/io/posix_fs` | `f46e394012a6e17d` | `posix_fs.c:328` | condition | stopped at a limit, left to v1 |

* **Two crash-against-check flips** (`lk/audit`): the mutant reads through a null or out-of-range pointer; whether the
  process dies or a check fails first depends on the compiled code and the memory layout, which differ between a
  standalone mutant and the switchable schema. They cannot be removed inside the schema. They are removed by sending
  every mutant whose schema runs crashed without a failed check through the v1 path. Cost: the 99 "crash-only" mutants
  of the five modules (5.5%), 397 s of 946 in round C.
* **Fifteen limit cases**: the mutant hangs in the first test that reaches it; the schema stops it once and leaves the
  mutant to the v1 path, where the hang is a timeout that does not stop the runs and a later test fails a check. Not a
  divergence: the schema did not run those tests. Without the hand-over the schema would pay a limit in every test (68
  limits and 185 s on `fmap` in an earlier build of this branch, against 23 and 13 s) and still need the v1 path for most.
* **The fourth flip of T124** (`posix_fs` `ops_at.c:36`, v1 crash, schema failed check) did not occur: that file no
  longer exists at this commit. That direction cannot be removed without running v1 for every mutant; it is kill against
  kill.
* Of the 99 confirmed crash-only mutants, 82 stay `killed-crash` and 17 become `killed-assert`; none becomes a survivor
  on these modules. The self-test did see the dangerous case with T124's fixture (a mutant the schema stops at its
  limit and v1 lets pass, because the optimiser folds the standalone loop away): `docs/mutate-schema.md`, "Confirm".

## Batch size

Chosen: **16 mutants per action and v1's test groups** (own tests together, others in 16s), the defaults of v1, for
every stage. Measured on the kill stage (round A tree, `relay/frame` and `lib/fmt/jpull`):

| Mutants per kill action | `frame` kill actions, action s, build wall s | `jpull` kill actions, action s, build wall s |
|---:|---|---|
| 16 | 17, 20.6, 17 | 33, 92.9, 96 |
| 64 | 4, 17.8, 17 | 7, 80.6, 98 |
| 1000 (one action) | 1, 15.7, 34 | 1, 60.8, 165 |

A bigger batch saves the unmutated run each action makes per started test (jpull: 166 baseline runs and 15 s at 16, 73
and 7 s at 64, 11 and 1 s in one action) and nothing else; one action per module serialises the stage. 64 is 13% cheaper
in action seconds at the same wall time on four cores, which is inside this measurement's noise, so the default stays
v1's; `kill_batch = 64` is there to be tried on the farm, where an action also costs its dispatch. The test groups were
not varied: `rigor grade` gives a module only its own tests, which are one group.

## What the numbers say

1. **The premise was half right.** Without the leak, v1's time on these modules is compile 22%, link 19%, runs 33%,
   runs stopped at a limit 26% (272, 229, 400 and 313 s of 1,214: the compile actions and the replayed run stage). The schema engine removes the
   links (229 s to 2 s) and two thirds of the runs (it runs a mutant only in tests that reach it: 2,697 runs against
   7,237). It does **not** remove the mutant compiles: steps 1 to 3b stay, because `unviable`, `equivalent` and
   `duplicate` are decided from the standalone objects, and they are now 29% of the schema engine's time and its
   largest fixed cost.
2. **Hanging mutants cost more than in v1, not less.** A mutant that hangs is stopped once by the schema and then goes
   through the v1 path, which pays its limits again. `lib/ds/fmap` (26 such mutants of 166) is 1.07x; `lk/audit` (none
   that hang) is 2.1x.
3. **On four cores the build is barely shorter** (352 s against 410 s): the kill and confirm stages wait for the
   compiles, and the confirm stage waits for the kills. On the farm the chain of dynamic stages is one step longer than
   v1's. Not measured there.

Two changes would move the result; neither is in this task, and both change what a class means:

* **Compile standalone only what the schema did not kill** (run every listed mutant in the schema, then compile and
  judge only the survivors, crashes and mutants outside the schema). On these modules that is about 7% of the mutants
  v1 runs (123 of 1,789), plus those of the 276 mutants v1 does not run that the schema does not kill,
  so roughly 250 of the 946 s would go (an estimate: 1.9x overall, not measured). The price: a mutant v1 calls
  `unviable` or `duplicate` that the schema kills would be counted as killed, and every mutant that does not compile
  standalone would have to be found in the schema by bisection (`relay/frame` has 25 `unviable` of 246; bisection costs
  about k log2 n schema compiles) or by reading the compiler's diagnostics. P003 5.1 says these compiles stay.
* **Do not confirm mutants the schema stopped at a limit** (`confirm = "survivors"`, built and tested). It would take
  most of the 397 s of confirm, but the schema would then pay a limit per test, and 15 of the 66 such mutants would be
  reported `killed-crash` where v1 says `killed-assert`; the self-test showed that a survivor can be reported killed
  this way.

**For T141** (seen while measuring, not part of this task): (a) with T124's `elig` fixture v1 itself gave one mutant two
different classes in two runs under load (its `-O0` object runs for about the 5 s limit); (b) v1 stops nothing at a
limit, so one hanging mutant costs a limit per test: 313 s of the 942 s of v1's replayed run stage here (64 timed-out runs
for 18 mutants in `fmap`, 275 in `posix_fs`); (c) `Popen.wait(timeout=...)` polls with a sleep that grows to 50 ms, which
is not small beside a 40 to 80 ms test run.

## Not measured, and caveats

* Nothing on the RE farm, nothing with the pinned Buck2, no remote cache behaviour (action keys, cache hits for an
  unchanged module): the cache granularity is only checked locally by the self-test (a changed test re-runs one kill
  action, one link, one reach run).
* One build per cell. The discarded round B also had one cell (`relay/frame` under v1) disturbed by the leaked
  processes of round A's last build, which were still running when it started.
* The stand-in is mine. T141's v1 may cost more or less; the schema engine's confirm stage moves with it.
* The runtime needs `/proc` of its own pid namespace and `PR_SET_CHILD_SUBREAPER` on the worker; both were there in the
  VM, neither was checked on the farm (the runtime fails the action if one is missing).
* CPU seconds of compile and link actions are not available; "action s" stands in.
