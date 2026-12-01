# Validating a branch: the affected-selftest map (T044)

The orchestrator used to pick selftests by hand. `tools/affected.py` and `tools/validate.sh` do it from a checked-in map.

## The map: `tools/affected.toml`

Ordered rules `{glob, selftests}`. The **first** rule whose glob matches a changed path decides that path; the selected
set is the union over all changed paths, plus `gate` (the unit tests), which is always selected. Selftest names:
`gate grade mutate structure product_checks profiles require sanmodes sim toolchain ctest fuzz third_party canaries trajectory_real perf android`; `all` stands for
every one of them.

Fail closed:
* A changed path that no rule matches selects **everything**.
* `rules/**`, `toolchains/**`, `prelude/**`, `.buckconfig`, `.buckroot`, `tools/buck2*`, `gate/rigor_lib/grade*` and
  `gate/rigor` select everything and come first.
* Renames count as a delete plus an add, so both paths are looked at.

Globs match the whole repo-relative path: `*` and `?` stay inside one path segment, `**` crosses segments.

A selftest script runs only when `tools/validate.sh` runs it (`selftest/<name>.sh` for a selftest name above) or a
script that runs calls it, as a step of that selftest (#387):

| script | a step of | builds in |
|---|---|---|
| `selftest/mutants_cache.sh` | `grade` | its own scratch product repo and grading trees |
| `selftest/mutants_lane.sh` (`tools/mutants`, `rigor lane-mutants`) | `grade` | its own scratch product repo, lane and grading trees |
| `selftest/embed.sh` (`c_embed`, #398) | `ctest` | the project root, in its own `selftest/scratch_embed` package; last step, after the cache steps that read `what-ran` |
| `selftest/rigor_py.sh` | `product_checks` | the project root |
| `selftest/worker_image.sh` (#363) | `product_checks` | the project root, in its own `selftest/scratch_wi`, and a copy of the project in `$TMPDIR` with its own daemon |

The rule of such a script, and of every file it reads, selects the selftest it is a step of: `selftest/mutants_lane.sh`,
`tools/mutants`, `canaries/new-module/**` (its edit and expected tests), `selftest/grade_product/**`,
`products/selftest/**` and every library module `lane_mutants.py` imports select `grade`; `selftest/embed.sh`,
`selftest/embed_product/**`, `gate/rigor_lib/bin2c.py` and every module `buckfiles.py` imports select `ctest`. A new script needs a selftest
name of its own or a call from a selftest that already runs in the right lane (see "Parallelism" below).
`gate/tests/test_affected.py` (`SelftestScriptsTests`) follows the calls and fails for a tracked `selftest/*.sh` that
nothing runs, for a script whose rule does not select its caller, and for a module of the lane's import closure that
does not select `grade`. `NOT_RUN_YET` in that test is empty: a script that nothing runs yet has to be named there,
and the test fails once it is run until the name is dropped.

When you add a file, add or extend a rule. `python3 -I tools/affected.py --check` (also a unit test) exits 1 and lists
every tracked file that is matched by no rule or only by a catch-all rule (glob `**`), so the map cannot rot silently.
A rule that is too narrow is the dangerous direction: when unsure, list more selftests.

## `tools/affected.py`

```sh
python3 -I tools/affected.py BASE HEAD          # selftests to run, one per line, stable order
python3 -I tools/affected.py --why BASE HEAD    # name<TAB>the first path and rule that selected it
python3 -I tools/affected.py --check            # every tracked file matches a specific rule
```

Stable order: gate, grade, mutate, structure, product_checks, toolchain, ctest, fuzz, third_party, canaries,
trajectory_real. Exit 2 on a usage or git error, 1 only for `--check` failures.

## Which canaries run: `tools/affected_canaries.toml` (#351)

When `canaries` is selected, the pack is narrowed too: a farm run grades the canaries the change can affect, every
`control` canary and the fixed smoke set, never fewer. The selection only decides which canaries run; each one is graded
and judged exactly as in a full run, and the runner's coverage check (every gate is the expected failure of some canary)
still runs over the whole pack.

A canary names gates in its `expect.json`: the keys of `fail` and `contains`, and the entries of `not_run`.

A change can never narrow its own run:
* A change to any `tools/affected*` file, `tools/validate.sh`, `canaries/runner.py` or `selftest/canaries.sh` grades the
  **whole pack**. This is decided in code (`GUARDED` in `tools/affected_canaries.py`) before either map is read.
* Otherwise both maps (`tools/affected.toml` and `tools/affected_canaries.toml`) are read as they are at the **merge
  base** (`git show BASE:...`), never from the head or the working tree. With the guard above, the head's maps are the
  base's anyway; the base read means nothing in the change itself decides what it skips.
* `tools/validate.sh` runs the merge base's copy of the selection tool (the four `tools/affected*` files from
  `git show`), so the code that selects is the base's too. If the base has no such tool, or it fails, the plan is the
  whole pack.

Then a changed path selects canaries in this order:

1. The path's rule in `tools/affected.toml` (above). No rule, or a rule that selects `all`: the **whole pack**. A rule
   without `canaries`: no canary.
2. `canaries/<id>/...` of an existing canary: that canary.
3. The first rule of `tools/affected_canaries.toml` whose glob matches (same globs as above): every canary that names
   one of its `gates`. `gates = ["all"]`: the whole pack. **No rule: the whole pack** (fail closed).

So only a path that a rule of `tools/affected_canaries.toml` names narrows the pack: the judges whose gate is clear
(`baselines.py`, `structure*`, `decoupling*`, `layering*`, `mutants*`, `lane_mutants.py`, `perf_gate.py`,
`perf_package.py`, `fuzz_gate.py`, `sim_judge.py`, `sim_policy.py`, `stub_judge.py`, `suppressions.py`,
`applicability.py`, `mutate/**`). Shared plumbing (`facts*`, `cscan.py`, `findings.py`, `runner.py`, ...), `ctest/**`,
`rt/**` and `canaries/_base/**` select the whole pack. So does `perf_judge.py`: its `CLASSES` is read by `perf_policy.py`,
which `facts_policy.py` uses to parse every product's policy, so a change there can reach any gate. The selection files
above select the whole pack through the guard, and `tools/affected.toml` maps them to `canaries` and `tripwires`.
`baselines.py` is mapped to `structure` because `baselines.CHECKS` names only `structure`; a unit test fails when
`CHECKS` names a gate that rule does not, so a new baselined check widens the rule in the same change. The smoke set is `smoke` in the same file: a few cheap canaries over the early gates, the
historical runner and `rigor verify` (`tier-forged`, which names no gate).

```sh
python3 -I tools/affected_canaries.py BASE HEAD          # the canary ids to grade, one per line, pack order
python3 -I tools/affected_canaries.py --why BASE HEAD    # run|skip<TAB>id<TAB>reason for every canary
python3 -I tools/affected_canaries.py --check            # every canary names a gate of gate/order.txt or always runs;
                                                         # every gate a canary or rule names exists; smoke ids exist
```
`--check` is also a unit test (`gate/tests/test_affected_canaries.py`). When you add a judge module, either add a rule
with its gates or leave it to the whole pack. A rule that is too narrow is the dangerous direction, and the nightly
full pack is what catches it.

What a selected run gives up, until the nightly run:
* a canary of another gate that the change makes fail in an unexpected second gate;
* the reach of the map is checked by review only: `--check` checks gate names, not imports (see #380);
* the tripwires are not narrowed (they always run whole, so nothing is lost there, but nothing is saved either);
* the `--uncached` proof when `weak-test` is not selected (the runner says `uncached: none (weak-test is not
  selected)`). `weak-test` stays the one uncached canary on purpose: it has the largest uncached action graph (the
  toolchain unpack, the facts build and two mutant waves), so it proves the most about the cache, and an uncached grade
  costs about 250 s on its own lane, which would be the critical path of most narrowed runs. Rotating a small selected
  canary instead would prove less on every run; the nightly whole pack grades `weak-test` uncached every night.

## `tools/validate.sh [--dry-run] [--full] BRANCH`

Run it in the val worktree (already merged with main). It takes the merge base of `main` and BRANCH, selects the
selftests, runs them, and prints one table: selftest, exit, seconds, last line.

The selftests are chosen by the **merge base's** `tools/affected.py` and `tools/affected.toml` (extracted with
`git show` into `$TMPDIR/validate/base-tools/`, run with `GIT_DIR` set to the worktree's repository), never the head's,
so a change cannot drop a selftest from its own run by editing the map. A change to any `tools/affected*` file,
`tools/validate.sh`, `canaries/runner.py` or `selftest/canaries.sh` adds `canaries` and `tripwires` whatever that map
says. If the base has no usable `tools/affected.py`, every selftest runs (fail closed; `--full` does this on purpose).
The table is followed by `selftests chosen by: ...`, which says which of these applied. What the merge base cannot
guard is `tools/validate.sh` itself: the farm runs the head's copy. Logs are
`$TMPDIR/validate/<selftest>.log`. `--dry-run` prints the plan and runs nothing. It never merges, pushes, fetches or
reads agent output. Exit 0 only if every selected selftest exited 0.

With `canaries` selected it writes `$TMPDIR/validate/canaries.plan` (every canary, `run` or `skip`, and why) and
`canaries.select` (the ids), passes `--select canaries.select` to `selftest/canaries.sh`, and prints after the table
(and in `--dry-run`) how many canaries it grades and skips, with a count per reason, for example:

```
canaries: grading 80 of 203, skipping 123; every canary and its reason: /var/tmp/validate/canaries.plan
     38 gate/rigor_lib/baselines.py: gates structure
     36 control
      6 smoke
```
The runner's log has the same count in its `SELECTION:` line.

`--full` validates as if every file changed (the base is the empty tree): every selftest and the whole canary pack.
It is the nightly run on `main`.

Parallelism: `gate`, `grade`, `canaries` (with `--jobs 32`; `tripwires` with `--jobs 12`, #350) and `trajectory_real` each get a lane of their own, because
they do not build in this project root. `grade` runs its steps `selftest/mutants_cache.sh` and `selftest/mutants_lane.sh`
last, one after the other, in its own lane: both build only in their own scratch trees. The selftests that do (`product_checks profiles require ctest toolchain fuzz sim sanmodes structure mutate
third_party`) share one Buck2 daemon and read `buck2 log what-ran`, which names the last command of the root, so they
run one after another in a single lane. `trajectory_real` needs `TRAJECTORY_REAL_DIR`; unset, it skips (exit 0) and the
table's last line says so.

## The nightly run

The farm validator runs on the farm host, outside this repository. The owner adds a timer there that runs, once a
night, in a worktree of its own checked out at `origin/main`: `TMPDIR=<its own dir> tools/validate.sh --full HEAD`, and
posts the result as commit status `nightly` on that `main` commit. It takes the same lock as the PR validator, so the
farm stays serial. The exact script and timer are in the pull request of #351.

## Timing

Every selftest script now prints a line `elapsed <S>s` to **stdout, immediately before** its final result line, so the
existing last line (`ALL CHECKS PASSED (n)`, `selftest/<x>.sh: all ...`) is still the last human-readable line the
orchestrator greps. `canaries.sh` already prints `exit N after Ns` as its last line, and `gate.sh` and `grade.sh`
are covered by other tasks.
