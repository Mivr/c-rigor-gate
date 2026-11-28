# T141: a timed-out mutant run leaves no process behind; mutant runs are limited by CPU time, not wall time

Repo: `Mivr/c-rigor-gate`. Branch `task/T141` from main. Read `mutate/tool.py` (`run_binary`, `link_and_run`,
`adaptive_limit`, `Limits`, `cmd_linkrun_batch`), `ctest/ctest.c` (the per-test fork, `setpgid(0, 0)`, `kill_tree`,
`TIMEOUT_S`, `LIM_CPU_CHILD_S`), `docs/mutate.md`, `plan/tasks/T121-mutants-grade-speed.md`,
`plan/tasks/T122-mutant-run-adaptive-timeout.md`, `gate/tests/test_mutants.py`.

## Why (measured by the orchestrator on 2026-11-28)
The mutation stage (`mutate/tool.py`, `rules/mutate.bzl`) is about 96% of gate machine time. Measured with local-only
Buck2 on the business-apps tree (120 modules, 36,655 mutants) on a Ryzen 9 7950X (32 threads) and a dual Xeon
E5-2690 v4 (56 threads):
- **Defect.** When `run_binary` times out it calls `os.killpg(process.pid, SIGKILL)`, but every ctest test child calls
  `setpgid(0, 0)` (`ctest/ctest.c`, `child_main`), so the hanging test child is in its own process group, survives, and
  spins until its `RLIMIT_CPU` of 20 s (`LIM_CPU_CHILD_S`). Mid-run on the 7950X there were 1,119 such orphans that had
  burned 17,204 CPU-seconds; machine load was 250 to 850. The farm's action wrapper does no process-tree cleanup, so the
  farm very likely leaks the same way (not verified).
- **Tuning.** On the 96-module sample: original 1,151 s (7950X) / 892 s (Xeon); with a scratch fix that kills every
  process of the binary's session on timeout 573 s / 532 s; with the fix and `TIMEOUT_MIN_SECONDS` 0.5 instead of 5,
  336 s / 354 s; with 0.1 no further gain (351 s / 360 s).
- **Verdict classes** against the farm reference: the fix alone changed 3 to 7 of 36,655 (existing flaky tests); a 0.5 s
  WALL-CLOCK minimum on the slower, loaded Xeon turned 220 assert kills into timeouts, and 0.1 s turned 412. Short
  wall-clock limits blur verdict classes under load, so the limit must be on CPU time.

## Do
1. **Leak fix.** After `run_binary` returns, by timeout or normally, no process started by that run may still exist.
   The binary is started with `start_new_session=True`, so every descendant is in its session unless it calls `setsid`;
   killing only the process group misses the ctest children. Kill and reap the whole tree (for example by session id
   via `/proc`, or by making the tool a child subreaper with `prctl(PR_SET_CHILD_SUBREAPER)` through `ctypes` and
   reaping what it adopts; pick one, say why, stdlib only). Zombies must not accumulate either.
2. **CPU-time limit.** Replace the wall-clock limit `clamp(20 x baseline wall, 5 s, 180 s)` with a limit on the CPU time
   consumed by the binary's process tree, derived from the baseline run's CPU time, with a minimum of 0.5 CPU-seconds
   (the measurement above shows 0.1 gains nothing). Keep a wall-clock backstop for a mutant that sleeps or blocks
   instead of spinning, generous enough that machine load cannot trigger it on a healthy run; choose it from the
   numbers and justify it. A baseline that itself times out keeps 180 s. Do not change `TIMEOUT_S` or any other limit
   in `ctest/ctest.c`.
3. **Verdicts must not change class**: a timeout stays `timed_out` with rc -9 and the same record shape; a run that
   fails a check stays a check failure. Show why a CPU-time limit cannot turn a survivor into a kill for a
   deterministic test, and that load no longer turns an assert kill into a timeout.
4. **Tests** in `gate/tests`: a fixture binary (built in the test with the host C compiler if one exists, otherwise a
   Python stand-in) that forks a child which calls `setpgid(0, 0)` and spins forever; assert that after the timed-out
   run no process of that session exists, that elapsed CPU and wall stay near the limit, and that a busy machine (start
   N spinning processes in the test) does not turn a fast passing run into a timeout. Extend the hanging-mutant
   selftest fixture from T122 if it exists.
5. **Docs.** Update `docs/mutate.md` (the limits table and the T122 paragraph) and `tools/affected.toml` if a new file
   needs mapping.

## Not in this task
`mutate/schema/**` (T142 is finishing the schema mutation engine there at the same time and does not touch the files
of this task), `rules/**`, `ctest/**`, `products/**`. No limit of the harness changes.

## Acceptance
`python3 -I -B gate/tests/run_parallel.py`; where Buck2 works (`tools/buck2` with the `.buckconfig.cache-only` overlay
and a reachable cache), also `selftest/mutate.sh`. Run what the machine can run and say exactly which ran. The
orchestrator re-runs the selftests and canaries on the RE farm and re-measures on the two machines.

## Allowed paths
`mutate/tool.py`, `gate/tests/**`, `selftest/**`, `docs/mutate.md`, `plan/tasks/T141-*.md`, `tools/affected.toml`.
NOT `mutate/schema/**`, `rules/**`, `ctest/**`, `products/**`.

## Rules
`AGENTS.md` applies. This task runs in a cloud VM, not on the on-prem lanes: the lane rules about `/var/tmp` paths and
`tools/job` do not apply there; use the checkout and a scratch directory inside it or under the home directory. Every
other rule stands: stay in the allowed paths, never weaken a check, Python 3 stdlib only, the report is not evidence.
First commit: this contract. Done means commits on `task/T141` and the branch pushed; no pull request merged, nothing
pushed to `main`. The last message is the report: the mechanism chosen and why, the numbers chosen and why, every
command run with its real result, what could not be run, and every deviation from this contract.
