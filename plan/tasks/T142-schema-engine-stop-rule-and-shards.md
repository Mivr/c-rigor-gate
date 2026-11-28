# T142: finish the one-binary (schema) mutation engine: stop rule, shards, CPU limits; measure it fairly against v1

Repo: `Mivr/c-rigor-gate`. Branch `task/T142` from main, then the prototype of T124 brought in from
`origin/park/T124-schema-engine` (merge or cherry-pick, resolved against today's main, which has moved since
2026-11-10). This file is the first commit after that. Read `plan/P003-gate-v2.md` section 5 (5.6 is the prototype's
result), `plan/metrics/schema-engine-proto-2026-11.md`, `docs/mutate-schema.md` and `mutate/schema/**` (from the park
branch), then v1: `mutate/tool.py` (`stop_kill`, `cmd_linkrun_batch`, `prior_killer`), `rules/mutate.bzl`
(`_test_groups`, the batch of 16, `_GROUP_TESTS`) and `plan/tasks/T121-mutants-grade-speed.md`.

## Why
The mutation stage is about 96% of gate machine time. v1 (`mutate/tool.py`, `rules/mutate.bzl`, `docs/mutate.md`)
compiles every mutant separately and, for every (mutant, test) pair, links a fresh binary and runs it. T124
(2026-11-10) prototyped a one-binary engine: one schema object per source with every mutant compiled in behind
`rigor_mut_active == <n>`, each test linked once, one fork per mutant (51 files, about 3,200 lines: `mutate/schema/**`,
the `c_mutants_schema` rule, `docs/mutate-schema.md`, `selftest/mutate_schema/**`). It was correct (1,776 of 1,780
mutants agreed with v1 on the kill class, the other four were kill against kill) but measured no faster and was
shelved (P003 5.6). The stated reasons: test run time dominated, and the prototype had neither v1's stop-at-first-kill
rule (T121) nor sharding across actions.

New evidence, 2026-11-28 (local-only Buck2, business-apps tree, 120 modules, 36,655 mutants, Ryzen 9 7950X): v1's run
stage was dominated by a defect, not by tests. A timed-out run left its ctest child spinning for 20 CPU-seconds,
because the child is in its own process group (`setpgid(0, 0)` in `ctest/ctest.c`) and the tool only killed the
binary's group; and the minimum wall-clock timeout was 5 s. With that fixed and a 0.5 s minimum, the 96-module sample
went from 1,151 s to 336 s, and the remaining tool time splits into mutant compiles 25%, per-run links 30%, test runs
34%, timeouts 11%. So compile plus link, which the one-binary engine removes, is now 55% of the stage. A wall-clock
limit this short blurred verdict classes on a slower loaded machine (220 assert kills recorded as timeouts), so limits
must be on CPU time. The owner now wants the engine finished: landed, measured fairly against v1, **not** wired into
`rigor grade`.

A parallel task, T141, fixes the leak and the limits in v1 (`mutate/tool.py`, `gate/tests/**`, `docs/mutate.md`).
Those files are not this task's.

## Before building anything
Check that Buck2 works where you run: `tools/buck2` with the `.buckconfig.cache-only` overlay (the comment at the top
of that file; `sbws-cache-up` if the environment provides it). If Buck2 cannot build `selftest/mutate_schema` there,
stop and report that as blocked with the exact error. Do not write the engine blind.

## Do
1. **Stop at the first kill**, with v1's exact meaning: once a run of a mutant fails a check (v1's `stop_kill`: exit 1
   and a failed-check result line), its later tests are not run and are recorded as v1 records them (`killed_by`). A
   crash or a timeout does not stop. A skipped run is never a pass.
2. **Shard the work** so the RE farm can spread it: mutants in batches per action and tests in groups, the way v1 does
   (16 and 16 as a starting point; measure and say what you chose), with action inputs that keep caching as
   fine-grained as v1's (a changed test re-runs only what depends on it).
3. **Limits in the fork loop.** Each mutant's child is limited by CPU time derived from the unmutated run of the same
   test in the same action (minimum 0.5 CPU-seconds, factor 20, a generous wall-clock backstop for a mutant that
   sleeps), and the whole process tree of a timed-out mutant is killed and reaped, including children in their own
   process group or session. No process may outlive the action.
4. **Kill classes identical to v1** wherever the mechanism allows. List every disagreement by mutant id with the
   reason (the prototype had four killed-assert against killed-crash flips: say whether each can be removed and at
   what cost). Keep the prototype's safeguards: no mutant silently dropped, baseline reproduced, not-eligible mutants
   counted with reasons.
5. **Self-tests.** Extend `selftest/mutate_schema/**` with a hanging mutant (spins forever), a sleeping mutant, a
   mutant killed by the second test only (stop rule), and a module split over two batches. Each must pass twice in a
   row.
6. **Measure** v1 against the finished engine on the five T124 modules (`lib/ds/fmap`, `lib/fmt/jpull`,
   `apps/lockers/relay/frame`, `apps/lockers/lk/audit`, `lib/io/posix_fs` of business-apps, if the product tree is
   available to you; otherwise on the largest self-test modules, and say so): actions executed, and seconds per stage
   (schema or mutant compile, link, run, timeouts), cold, without the remote action cache for the mutant actions.
   Write the table to `plan/metrics/schema-engine-v2-2026-11.md` with a plain go or no-go and what the numbers say.
   v1 in the checkout still has the process leak and the 5 s minimum unless T141 has merged: state which v1 was
   measured.
7. **Docs.** Update `docs/mutate-schema.md`.

## Not in this task
Wiring the engine into `rigor grade` or `rigor mutants`; any change to `c_mutants` or to the behaviour of
`rules/mutate.bzl`; `mutate/tool.py`, `gate/**`, `docs/mutate.md`, `ctest/**`, `products/**`,
`plan/P003-gate-v2.md`.

## Acceptance
The orchestrator re-runs on the RE farm; the report is not evidence. `selftest/mutate_schema.sh` passes twice in a
row, with the four new cases of item 5; `python3 -I tools/affected.py --check`; the table of item 6 with its go or
no-go; every class disagreement listed by mutant id.

## Allowed paths
`mutate/schema/**`, `rules/**` only for the `c_mutants_schema` rule and its helpers, `selftest/mutate_schema/**`,
`docs/mutate-schema.md`, `plan/tasks/T142-*.md`, `plan/metrics/schema-engine-v2-2026-11.md`, `tools/affected.toml`.

## Rules
`AGENTS.md` applies. The lane rules about `/var/tmp` paths and `tools/job` were written for the on-prem lanes: in a
cloud VM use the checkout and a scratch directory under your home, and keep every other rule (stay in the allowed
paths, never weaken a check, stdlib-only Python, your report is not evidence). Done means: commits on `task/T142`,
the branch pushed, no pull request merged and nothing pushed to `main`. Your last message is the report: what you
built, the measurement table, every class disagreement, every command you ran with its real result, what you could
not run, and any deviation from this brief.
