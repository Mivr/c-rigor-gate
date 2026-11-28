# T143: schema engine round 3: a limit stop is final, standalone compiles only for what the engine did not settle, a 5 s wall backstop

Repo: `Mivr/c-rigor-gate`. Branch `task/T143` from `origin/task/T142` (b966d0d5, the finished T142; it is not merged).
Commit this file as `plan/tasks/T143-schema-engine-limit-final-and-lazy-compile.md`, first commit of the branch. Read
`docs/mutate-schema.md`, `plan/metrics/schema-engine-v2-2026-11.md`, `plan/tasks/T142-*.md`, `mutate/schema/**`,
`rules/mutate_schema.bzl`, then v1: `mutate/tool.py`, `rules/mutate.bzl`, `docs/mutate.md`.

## Why
T142's own verdict was no-go as built: 1.4x. The orchestrator measured the whole product tree the same day
(business-apps, gate item 379, all 192 mutant modules, 55,484 mutants, local-only Buck2, no cache, Ryzen 9 7950X, 32
threads; action seconds from the Buck2 event logs):

| | action seconds | build wall, 96 app modules | build wall, 72 lib modules |
|---|---|---|---|
| v1 with T141's tool | 19,970 | 310 s | 586 s |
| engine at 6aaa23c | (120 modules only: 7,178 against v1's 10,493) | 420 s | not run |
| engine at 6aaa23c, `WALL_MIN_MS` 5000 instead of 30000 | 15,170 | 253 s | 761 s |

The engine's 15,170 s are `schema_kill` 5,666 (37%), the v1 path (`confirm`) 5,019 (33%), the standalone compiles
(`mutant_compile` + `mutant_compile_o0`) about 4,200 (28%), everything else about 300.

* **The v1 path mostly pays limits again.** Of its 5,019 s, 3,288 s are runs stopped at a limit (2,815 s at the CPU
  limit, 473 s at the wall backstop), 660 s links, 1,034 s runs that ended by themselves. `lib/io/tls_stream` has one
  confirm action of 558 s and one of 457 s; they are the end of the build.
* **What the v1 path changed** (final class against the class the schema runs alone gave, 192 modules):
  868 mutants with a run stopped at a limit: 642 stay `killed-crash`, 226 become `killed-assert`, **none becomes
  `survived`**. 1,028 crash kills without a limit: 964 stay, 63 become `killed-assert`, 1 becomes `survived`
  (`apps/lockers/lkapp/runtime/src/opener.c:19`, logical, `9fc948724695fc96`). 843 schema survivors: 823 stay, 19 become
  `killed-assert`, 1 `killed-crash`. 286 unreached: all `survived`.
* **Standalone compiles.** 68,371 compiles at about 58 ms; 4,236 mutants do not compile. The schema compiles of all
  338 sources together take about 90 s.
* **Clock.** The build is full (32 actions) for 160 to 200 s and then runs 1 to 8 actions for minutes: the chain
  compile, kill, confirm of a few modules. More workers do not shorten that.

Owner decisions, 2026-11-28 (both change what a class means, both accepted):
1. A mutant the engine stopped at a limit is **not** re-run through the v1 path.
2. Standalone compiles only for the mutants the engine did **not** settle.

## Do
1. **A limit stop is final.** New `confirm` value, and the new default: every mutant goes through the v1 path as with
   `"crashes"` **except** one that has a schema run stopped at a limit (CPU or wall). That mutant is classed by the
   engine; its later tests, in this group and the next, are not run (recorded so that `collect` can tell them from a
   pass, as `killed_by` is). Give it its own class label in the report (for example `killed-limit`), counted apart and
   comparing equal to v1's `killed-crash`, so the owner can audit the set. A crash that is not a limit, a survivor, an
   unreached mutant and a mutant outside a schema still go through the v1 path. `"crashes"`, `"survivors"` and
   `"none"` keep their meaning; `--limit-hands-over` stays what `"crashes"` uses.
2. **Wall backstop.** `clamp(20 x the baseline's wall time, 5 s, 180 s)`, T141's rule, in place of the 30 s minimum
   and the `4 x CPU limit` term. Say in the docs what keeps a healthy run under load away from it (the CPU limit is the
   one that decides; the backstop is for a mutant that sleeps).
3. **Standalone compiles only for what is not settled.** New attribute (for example `standalone = "unsettled" | "all"`,
   default `"unsettled"`). With `"unsettled"`:
   * every listed mutant goes into the schema, also those v1 would not run (`equivalent`, `duplicate`);
   * a mutant that does not compile must be found from the schema compile (bisection, or the compiler's diagnostics
     mapped back to mutants: measure both if you can, choose, and give the number of schema compiles per source on the
     product modules); it is `unviable` as today, with the compiler's message;
   * the standalone `-O2` compile and the `-O0` compile happen only for the mutants that go to the v1 path (rule 1),
     and `equivalent` / `duplicate` are decided among those, as v1 decides them;
   * a mutant the engine killed (failed check or limit) is killed, whatever v1 would have called it. Report how many
     there are (`killed_without_standalone`).
   With `"all"` the engine behaves as at b966d0d5, and the report adds one count: mutants v1 calls `equivalent` that
   the engine killed. That count must be 0 in the self-test and is evidence for the product tree (an equivalent mutant
   cannot fail a check; a non-zero count is a defect of the schema or of the equivalence test, to be listed by id).
4. **The longest actions.** After 1 to 3, list the ten longest actions on the product modules you can build. If one
   is longer than 60 s on your VM, say why and propose a way to cut it that keeps action keys free of anything
   measured (no times, no machine-dependent values in an action's inputs). Proposal only.
5. **Self-tests** (`selftest/mutate_schema/**`), each passing twice in a row and on a worker of any speed:
   a mutant stopped at a limit that has a second test (one limit, no v1 run, the new class); a fixture where the
   standalone `-O2` object passes and the schema run is stopped at the CPU limit, deterministic (the report must show
   it under the new class and the self-test must say in words that this is the accepted difference, with the owner
   decision's date); a source with several mutants of which two do not compile (both found, the others run); a
   duplicate pair where one is killed (counted as killed with `"unsettled"`, as duplicate with `"all"`); both values
   of `standalone` and the four of `confirm` on one module, with the classes compared.
6. **Measure** on the five T124 modules, as T142 did and on the same footing: seconds per stage for
   b966d0d5's defaults against the new defaults, and the class transitions (schema class to final class) for both.
   Write `plan/metrics/schema-engine-v3-2026-11.md` with a plain go or no-go. Carry the orchestrator's table above into
   it, marked as the orchestrator's.
7. **Docs.** `docs/mutate-schema.md`: the two rules, what each changes in a verdict, the counts that make it visible.

## Not in this task
Wiring the engine into `rigor grade` or `rigor mutants`; `mutate/tool.py`, `gate/**`, `docs/mutate.md`, `ctest/**`,
`products/**`, `plan/P003-gate-v2.md`; any change to `c_mutants` or to the behaviour of `rules/mutate.bzl`; the limit
rule itself (factor 20, 0.5 s CPU minimum stay); batch sizes.

## Acceptance
The orchestrator re-runs on the RE farm and on the product tree; the report is not evidence.
`selftest/mutate_schema.sh` passes twice in a row with the cases of item 5; `python3 -I -B gate/tests/run_parallel.py`
passes; `python3 -I tools/affected.py --check`; the table of item 6. On the orchestrator's footing the engine should
fall from 15,170 to about 8,500 action seconds for the 192 modules, and every difference of final class against v1 is
listed by mutant id with the rule that caused it (limit final, no standalone compile, or neither).

## Allowed paths
`mutate/schema/**`, `rules/**` only for the `c_mutants_schema` rule and its helpers, `selftest/mutate_schema/**`,
`selftest/mutate_schema.sh`, `docs/mutate-schema.md`, `plan/tasks/T143-*.md`,
`plan/metrics/schema-engine-v3-2026-11.md`, `tools/affected.toml`.

## Rules
`AGENTS.md` applies. In a cloud VM use the checkout and a scratch directory under your home instead of the on-prem
`/var/tmp` lanes, and keep every other rule (stay in the allowed paths, never weaken a check, stdlib-only Python, your
report is not evidence). Check first that Buck2 builds `selftest/mutate_schema` where you run (`tools/buck2` with the
`.buckconfig.cache-only` overlay); if it cannot, stop and report the exact error. Done means: commits on `task/T143`,
the branch pushed, no pull request merged, nothing pushed to `main`. Your last message is the report: what you built,
the tables, every class difference by id, every command with its real result, what you could not run, every deviation.
