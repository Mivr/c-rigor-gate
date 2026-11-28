# Schema mutation engine (T124 prototype, finished in T142, round 3 in T143; P003 section 5)

Step 4 of `docs/mutate.md` relinks every test with every mutated object and runs it in a fresh process. The schema
engine compiles every mutant of a source into **one** object, switchable at run time, links each test **once** and runs
each mutant in a forked child of that one binary. It stands **beside** the v1 engine: it is not wired into `rigor grade`
or `rigor mutants` and changes no verdict. Measurements: `plan/metrics/schema-engine-v3-2026-11.md` (T143),
`plan/metrics/schema-engine-v2-2026-11.md` (T142) and `plan/metrics/schema-engine-proto-2026-11.md` (the T124 prototype).

**T143, two owner decisions (2026-11-28), both the defaults; both change what a class means** (section "The two rules
of T143"): a run stopped at a limit is final (`confirm = "limit-final"`, class `killed-limit`), and only the mutants the
schema did not settle are compiled standalone (`standalone = "unsettled"`).

```
load("@gate//rules:mutate_schema.bzl", "c_mutants_schema")
c_mutants_schema(name = "core_mutants_schema", module = ":core", tests = [":core_test"], deps = [])
```
`buck2 build //pkg:core_mutants_schema` yields `report.json` (`"engine": "schema"`); the sub-target `[timing]` yields
the run times of the schema runs (measurements only). Parameters: `batch` (mutants per action, default v1's 16),
`kill_batch` (mutants per kill action when it should differ; the compile and confirm actions keep `batch`),
`confirm` (`"limit-final"` default, `"crashes"`, `"survivors"`, `"none"`: which mutants also go through the v1 path,
below), `standalone` (`"unsettled"` default, `"all"`: which mutants are compiled standalone), `unviable_search`
(`"diagnostics"` default, `"bisect"`: how the mutants that break a schema compile are found), `stop_on` (`"assert"`
default, `"never"`).
`python3 -I -B mutate/schema/schema_compare.py compare --v1 V1_REPORT --schema SCHEMA_REPORT [--strict]` compares the
report with v1's. Self-test: `selftest/mutate_schema.sh`. Files: `mutate/schema/` (`schema.py`, `schema_rt.c`/`.h`,
`schema_tree.c`/`.h`, `schema_run.py`, `schema_compare.py`, `schema_measure.py`) and `rules/mutate_schema.bzl`.

## Pipeline

| Step | What |
|---|---|
| 1, 2 | **Shared with v1** (the same helpers of `rules/mutate.bzl`, exported by its `mutate_helpers` struct): `mutant_list` (`gen.py`), the baseline compile (`-O2` and `-O0`) and the baseline runs. |
| 4a `schema_gen` | Per source with mutants, one action (`schema.py generate`) over **every listed mutant** (T143; also those v1 would not run): the AST of the module's exact command, the plan, **one** compile of the schema source with the module's exact compile command; if it does not compile, the offenders are found from the compiler's diagnostics (below). Output: schema object, schema source (for inspection), table. |
| 4b `schema_link` | Per test, one link: the test's objects, the schema objects (the baseline object for a source without live mutants), `-Wl,--wrap=main`, the libraries, `schema_rt`. |
| 4c `schema_reach` | Per test, one run with no mutant active. It writes the results (normalised exactly like a v1 `linkrun` record) and the reach set. The report checks the record against v1's baseline run (`baseline_reproduced`); the kill actions of the test's group use the reach set to leave the test unstarted when it reaches none of their mutants. |
| 4d `schema_kill` | One action per **batch of mutants and group of tests** (below). |
| 3, 3b | The standalone `-O2` compile and the `-O0` compile of the candidates for equivalent/duplicate (v1's helpers), **only for the mutants the schema did not settle** with `standalone = "unsettled"` (after 4d), for every mutant with `"all"` (beside 4a to 4d). `_decide` makes v1's `_stage3` decision (viable, not `equivalent`, not `duplicate`, and which object) over those mutants, in list order. |
| 4e confirm | The **v1 path**, unchanged (`tool.py linkrun-batch`, the standalone objects, v1's batches, groups and stop rule; category `mutant_run`, identifier `confirm/...`), for the mutants the schema did not settle that v1 runs (below). |
| 5 `schema_report` | `schema_compare.py collect`: one report. `schema_timing`: the times, apart. |

## Shards: batches of mutants, groups of tests (T142)

The kill actions are cut exactly as v1 cuts its `mutant_run` actions, by the same functions:

* **Batches**: every listed mutant (T142: the mutants v1 would run), in v1's batch order (source, function, id), in batches of at most `batch`
  (`_batches`: a function that fits is never split; `kill_batch` gives the kill actions a size of their own). A batch
  may span sources.
* **Test groups**: `_test_groups`: the tests of the module's own package together, the others in groups of 16.
  `rigor grade` gives a module only its own tests, so there it is one group.
* One `schema_kill` action per (batch, group). Its inputs are the binaries and the reach runs **of that group's tests
  only**, the tables, the ids of the batch and the output of the same batch's group before. So a changed test relinks its own binary and
  re-runs the reach action of that test and the kill actions of its group; a later group re-runs only if a kill of the
  earlier one moved (its input file changed). A changed source re-runs everything, as in v1 (every mutant object and
  every link contains the source). The self-test checks this with one changed test (`second`).

Inside the action (`schema_run.py kill-group`) the tests run in v1's order. A test whose reach run (4c) executed the
site of none of the batch's open mutants is not started: those mutants are `{"unreached": true}` for it by that run.
(On `relay/frame` 36 of 55 starts made nothing but their baseline before this rule.) For every other test the binary
is started **once**, with the list of the batch's mutants that are still open:

1. the binary runs the test unmutated in a child: this **baseline of the action** records which sites the test executes
   and how much CPU and wall time it takes (the limits below are derived from it, on the same machine under the same load);
2. per open mutant: if the baseline did not execute its site the run is not made (`{"unreached": true}`: with the site
   never executed the run would be the baseline's); otherwise `fork()`, activate the mutant in the child, run the real
   `main`, wait under the limits.

Compared with v1 an action saves a link per run and the runs of unreached mutants, and pays one unmutated run per
started test and action (v1 pays it too since T122).

### Stop at the first kill

v1's rule with v1's code (`tool.stop_kill`, loaded from `mutate/tool.py`): once a run of a mutant **failed a check**
(exit status 1 and a failed-check result line) its later tests are not run; they are recorded as v1 records them,
`{"killed_by": TEST}`. A crash or a run stopped at a limit does not stop the mutant's runs (the class is `killed-assert`
when *any* test fails a check). From one group to the next the kills travel in the action's output (`"killed"`), which
is the next group's `--prior` input, as v1's per-mutant record files are. A skipped run is never a pass: `classify`
counts `killed_by` as the failed check that caused it, and `collect` fails if a mutant has no entry for a test.
`stop_on = "never"` runs every reached test (the self-test uses it to show that the rule only removes runs).

### A run stopped at a limit is final (T143, the default)

With `confirm = "limit-final"`: after a run of a mutant was stopped at a limit (CPU or backstop), the schema does not
run it again; its later tests, in this group and the next, are recorded as `{"limit_by": TEST}` (the action's output
carries them as `"limited"`, as it carries kills). The mutant does **not** go through the v1 path: its class is
`killed-limit`. `classify` counts a `limit_by` entry as the limit that caused it; `collect` fails if the test it names
has no run of that mutant stopped at a limit, or if such a mutant has v1-path runs. A failed check before the limit is a
kill as always (`killed-assert`); a crash without a limit still goes through the v1 path.

### With `"crashes"`, a run stopped at a limit hands the mutant to the v1 path (T142)

Only with `confirm = "crashes"`, where every mutant without a failed check goes through the v1 path
anyway: after a run of a mutant was stopped at a limit, the schema does not run it again; its later tests, in this
group and the next, are recorded as `{"left_to_v1": TEST}`. The v1 path makes all of the mutant's runs, with v1's
stop rule, and decides its class, so no class depends on the runs left out. This is not v1's stop rule (a timeout does
not stop the runs that decide a class); it only keeps a mutant that hangs from costing the schema one limit **per
test** on top of what the v1 path pays for it. `collect` fails if a mutant with such an entry has no v1-path runs.
With `"survivors"` or `"none"` the schema's own runs decide the class and every test is run.

## Limits and the process tree (T142)

Set in the fork loop (`schema_rt.c`), per start of a test binary, from that start's own baseline run:

| Limit | Value |
|---|---|
| CPU time of the mutant | `clamp(20 x baseline CPU, 0.5 s, 180 s)`, summed over **every process** of the mutant |
| wall-clock backstop | `clamp(20 x baseline wall, 5 s, 180 s)` (T143: T141's rule for v1; T142 had `max(..., 4 x the CPU limit)` and a 30 s minimum): for a mutant that sleeps |
| the baseline itself | 180 s of CPU, 180 s of wall; a baseline that hits one gives its mutants both maxima (T122) |

A run stopped at either limit is recorded as v1 records a timeout (`rc` -9, `timed_out` true).

**What keeps a healthy run away from the backstop under load.** The CPU limit decides: it counts CPU time, which a
loaded machine does not inflate, and a mutant that computes is stopped by it. The backstop is only for a mutant that
sleeps or waits. It is derived from the wall time of the baseline run that the same start of the same binary made a
moment earlier, under the same load, so a run that is as slow as its baseline gets 20 times its baseline's wall time,
and at least 5 s: a 10 ms test would have to run 500 times slower than its own baseline to reach it. A run that the
load slows down more than 20-fold between its baseline and itself can be stopped by the backstop; it is then a limit
stop (`killed-limit` with the default), which the timing file counts apart (`timeouts_wall`). For a mutant that spins,
both limits come near the same moment only when the machine gives it less than a twentieth of a CPU; which one fires
changes nothing in the record.

**Why the tree.** A mutant's child is a ctest runner. ctest forks one process per test and puts it in a process group
of its own (`setpgid(0, 0)`), and a test may fork again, start a session, or leave an orphan. Killing the runner's
process group, as v1 does, leaves the test process spinning until its own `RLIMIT_CPU` (20 CPU-seconds) beside the
next mutants. Here "the mutant" is every descendant of the fork loop:

* the fork loop is a **child subreaper** (`prctl(PR_SET_CHILD_SUBREAPER)`): an orphaned descendant becomes its child;
* `schema_tree.c` finds the descendants by their parent chain in `/proc` (no allocation, static tables), sums their CPU
  time (`utime + stime + cutime + cstime` of every live or unreaped one) and, at a limit, sends each `SIGKILL` and reaps
  until `waitpid(-1)` says there is no child left;
* the same reap runs after **every** run that ended by itself (normally one `waitpid` that says "no child"), so an
  orphan of one mutant never runs beside the next and nothing outlives the binary;
* the CPU time is read only when a single-threaded mutant could have used up half of what is left of its limit (first
  after 0.25 s of wall time for the 0.5 s minimum), so a run that ends by itself early never costs a look at `/proc`;
  the loop waits in `sigtimedwait(SIGCHLD)`, so a child that ends is noticed at once (the prototype polled).
  A mutant with several busy threads can overshoot the CPU limit by the time between two looks.
* `schema_run.py` is a subreaper too and, after each start of a binary, looks for descendants of its own: any it finds
  is killed and **fails the action** ("process(es) outlived ..."). The runtime's promise is checked, not assumed.

Prerequisites on the worker: `/proc` of the action's own pid namespace, and `PR_SET_CHILD_SUBREAPER` (Linux 3.4). The
runtime fails the action if either is missing; it never runs a mutant it could not kill.

**What the limits change.** The limit is on CPU, so a loaded machine cannot turn a failed check into a timeout. The
minimum is ten times lower than v1's 5 s of wall time, so a mutant that makes a loop long but finite is now stopped
where v1 (until T141) lets it finish; and the schema's code cannot fold a mutated loop the way the optimiser folds
the standalone mutant. Both make "stopped at a limit" in the schema mean less than a failed check: see confirm.

## Confirm: the v1 path for what the schema did not settle

A mutant is **settled by the schema** when a schema run killed it by a failed check, or (T143, the default
`confirm = "limit-final"`) when a schema run was stopped at a limit. Every other mutant v1 runs goes through the v1
path, and its class is the v1 path's:

| The schema runs say | Why the v1 path |
|---|---|
| not in a schema (`ineligible` with a reason, `schema-unviable`) | the schema has no run of it |
| `unreached`, `survived` | P003 4e: only the v1 path may declare a survivor |
| crashed without a failed check and without a limit | the class can differ (below) |
| stopped at a limit | only with `"crashes"` (T142): the class can differ; with `"limit-final"` the class is `killed-limit` |

`confirm = "crashes"` is T142's default (a limit goes through the v1 path too), `"survivors"` leaves crashes and limits
to the schema, `"none"` runs no v1 path at all (the prototype's behaviour: mutants outside the schema are only counted).
The report says who settled each mutant: `runs` and `schema_class` are the schema's, `confirm` the v1 path's runs,
`class` the final one.

**Why crash kills are confirmed.** Two effects were measured:

* *A kill by a limit that v1 does not make.* Seen with T124's fixture `elig` (`while (b < 3) { b++; }`, `b` an
  `int`): the standalone mutant's loop is folded away by the optimiser and the test passes at once (v1: **survived**);
  the schema's loop is real and is stopped at its limit. Since T143 this is an **accepted difference** with the default
  (below); the self-test shows it deterministically with `lazy.c` (`lazy_sum`, `i++` made `i--`).
* *Crash against failed check.* The T124 prototype measured four flips on 1,780 mutants of business-apps (a null or
  out-of-range read dies or fails a check depending on the compiled code and layout); a crash without a limit still
  goes through the v1 path for that reason.

The flip in the other direction (the schema fails a check where v1 crashes) cannot be removed without running v1 for
every mutant; it is kill against kill and is listed by `schema_compare.py compare`.

## The two rules of T143 (owner decisions, 2026-11-28)

Both are the defaults; `confirm = "crashes", standalone = "all"` gives T142's verdicts back (with every listed mutant
in the schema, which only adds schema runs).

**1. A limit stop is final** (`confirm = "limit-final"`). *What it changes in a verdict:* a mutant whose schema run was
stopped at a limit is `killed-limit`, where v1 can say `killed-crash` (the same: `killed-limit` compares equal to it),
`killed-assert` (a later test fails a check in v1; the schema never runs that test) or `survived` (v1's object does
not hang: the optimiser folded the loop, or the mutant is only slow in the schema, whose sites cannot be folded). On
the orchestrator's 192 modules, of 868 mutants with a limit, 226 were `killed-assert` and none `survived` in v1.
*Near the limit the class is not reproducible.* A mutant whose run ends close to its CPU limit (it fails a check
after a little less, or a little more, than 20 x its baseline's CPU time) can be `killed-assert` in one build and
`killed-limit` in the next: CPU time varies from run to run. Seen on `lib/fmt/jpull` (T143's three builds of one
engine on one tree, `plan/metrics/schema-engine-v3-2026-11.md`): `05d4ffc7cfd5f3eb`, `9610c80d99a8c73f`,
`a00af1d83de51437`. Both are kills, so no survivor depends on it, and with `"limit-final"` both settle the mutant, so
the standalone compiles and the v1 path do not change with it. But the kill action that made the run writes a
different output (a record stopped at a limit and `"limited"` instead of a failed check and `"killed"`), and that
output is an input of the later actions: the kill actions of the same batch in the later test groups (their
`--prior`) get a new action key and run again instead of coming from the cache, and so does the report
(`schema_report` reads every kill output), whose bytes differ. On a shared cache the first output stored is the one
later builds reuse until that kill action runs again (a changed test or source of its group). With `"crashes"` the
same runs went through the v1 path, whose class did not depend on them; the kill outputs differed there too.

*What makes it visible:* the class `killed-limit` is counted apart (`summary.classes`), its mutants are listed
(`summary.killed_limit`), `skipped_after_limit` counts the runs left out, and `compare` names the rule `limit-final` for
every difference it causes.

**2. Standalone compiles only for what is not settled** (`standalone = "unsettled"`). Every listed mutant goes into the
schema, also those v1 would not run. The standalone `-O2` compile, and the `-O0` compile of the candidates, are made
only for the mutants that go to the v1 path by rule 1 (and for those outside the schema, which always do); `unviable`,
`equivalent` and `duplicate` are decided among those, by v1's rule (`_decide`). A mutant that breaks the schema compile
is found from the schema compile (below), so it is outside the schema, compiled standalone, and `unviable` with the
compiler's message if it does not compile there either. *What it changes in a verdict:* a mutant the schema killed (by a
failed check, or by a limit under rule 1) is killed, whatever v1 would have called it: a `duplicate` of a killed mutant
is killed too, an `unviable` mutant that compiles inside the schema (a literal that is a constant only standalone; an
operator inside the parentheses the wrapper adds, which silences `-Wparentheses`) can be killed, and a duplicate decided
among the unsettled mutants only can be run where v1 calls it a duplicate. An `equivalent` mutant cannot fail a check,
so it is never killed by a check. *What makes it visible:* `summary.killed_without_standalone` (mutants killed with no
standalone compile), `standalone_compiled`, `v1_not_run` (v1's verdicts among the compiled), `transitions` (class of
the schema runs -> final class), and `compare` names the rule `no-standalone-compile` for every difference it causes.

With `standalone = "all"` every mutant is compiled standalone, v1 decides over the whole list and its `unviable`,
`equivalent`, `duplicate` stand even when a schema run killed the mutant; `summary.equivalent_killed` lists the mutants
v1 calls `equivalent` that a schema run killed. It must be empty (the self-test checks it on every `"all"` report): a
non-empty list is a defect of the schema or of the equivalence test.

## The schema source

For each mutant that is **schema-eligible** the generator writes a switch into the source, keeping every line number
(`#include "schema_rt.h"` and `#line 1` come first). `rigor_hit(N)` (`schema_rt.h`, inline) sets byte N of the reach bitmap
and returns whether mutant N is the active one.

| Mutant | Written as |
|---|---|
| relational, arithmetic, logical, compound assignment, `++`/`--`, literals, enumerator, `return` value | `(rigor_hit(N) ? (mutated) : (original))` over the whole AST expression the operator belongs to |
| `condition` | `((cond) ? !rigor_hit(N) : rigor_hit(N))`: the pointer or integer type of `cond` cannot make the conditional ill-typed, and the condition is evaluated either way |
| `statement-deletion` | `if (!rigor_hit(N)) { call(); }` |
| `function-body` | `if (rigor_hit(N)) { <v1's replacement body> }` as the first statement of the body (a void body gets its `return;`: v1 replaces the whole body, here it must stop the original) |
| `not-removal` | `!x` -> `x` when the value stays an `int` (the operand promotes to `int`); in a context that only tests for zero (`if`, `while`, `&&`, `||`, `!`, `?:`) `!!(x)`; otherwise not eligible (`type-change`) |

Nested ranges: the inner wrapper goes inside the outer one's `original` arm (so an inner site is reached only when the
outer one is inactive, which is exactly when it runs in v1). Equal ranges chain (`hit1 ? m1 : (hit2 ? m2 : orig)`).
The mutated arm is the original text with v1's replacement applied, so it contains no wrappers.

### Eligibility (from the AST parent, never from text)

Not eligible, one reason code each (counted in the report; in a full engine these go through the v1 path):

| Reason | When |
|---|---|
| `constant-context` | an ancestor up to the function is a `ConstantExpr` (case label), `StaticAssertDecl`, enumerator, bit-field, designator, `sizeof`/`alignof`, or a `static`/`extern`/thread-local `VarDecl` (a static local's initialiser) |
| `array-string-init` | a string literal that is a direct child of a `VarDecl` or `InitListExpr` (an array initialiser; a pointer's literal sits below an array-to-pointer conversion) |
| `type-change` | the replacement would give the conditional another type: an integer literal whose successor has another C17 type (`2147483647` -> `2147483648`), a `u`/`U`/`u8` character literal, a `!x` whose operand is not `int`-promoted outside a zero test |
| `partial-overlap` | the wrapped ranges of two mutants overlap without nesting |
| `directive-in-range` | the wrapped text contains a preprocessor line (it would be written twice) |
| `no-anchor` | no AST node matches the mutant: fail closed, never silently dropped (zero in every module measured) |
| `schema-unviable` | the schema did not compile with it; found from the compiler's diagnostics, or by bisection (below) |

File-scope initialisers are never mutants (`gen.py` mutates function bodies only).

### Finding the mutants that break the schema compile

T143 puts every listed mutant into the schema, so the mutants that do not compile (v1's `unviable`) are in it too and
must be found from the schema compile. Two searches (`unviable_search`):

* **`"diagnostics"` (default).** The renderer records, for every wrapper, which bytes of the schema source it became.
  Each error the compiler reports in the schema source (`file:line:col: error:`, colour codes removed; `#line 1`
  follows the two-line prologue) blames the **innermost** wrapper that holds its position: the mutated arm of an
  expression holds only its own mutant's text, and every other text of a wrapper also compiles in the baseline, so an
  error there comes from that wrapper or one inside it. The blamed mutants are left out and the rest compiled again
  (into the object), until it compiles. An error that no wrapper holds (a frame size, reported at the function) ends
  the rounds and the rest is searched by bisection. A mutant blamed wrongly is not lost: like every mutant outside the
  schema it is compiled standalone and goes through the v1 path. Cost: one compile per round, and one round finds every
  offender the compiler reports at once (up to its 20-error limit).
* **`"bisect"`** (T142's search). With the mutants known to compile (`base`), the shortest prefix of the rest that
  fails ends at an offender (binary search); that mutant is left out, the search continues. k offenders cost about
  k log2 n compiles. The result is verified by compiling the final set.

The table records the search, its `compiles` and, for the diagnostics, the mutants each round blamed (`rounds`).
Indices are assigned before the compile, so a left-out mutant leaves a gap in the numbering. Typical offenders: text
that cannot be written twice (a `struct` defined inside the expression), and warnings the sealed flags turn into errors
(`a | b & c`, `a || b && c`).

## The runtime (`schema_rt.c`, `schema_tree.c`)

Linked with `-Wl,--wrap=main`, `__wrap_main` strips its own options (`--rigor-mode`, `--rigor-reach`, `--rigor-list`,
`--rigor-dir`) and calls the test's own `main` (`ctest/` is not touched):

* no option: the real `main`, nothing active;
* `reach`: the unmutated run in a child (the same code as the baseline of `kill`); the reach bitmap is an anonymous
  **shared** mapping (ctest runs every test in a forked child), written to a file, one index per line;
* `kill`: a list file of `INDEX NAME` lines. The baseline first, then per line either `NAME unreached` or a forked
  child with the index active and `--out DIR/NAME.res`. One line per run goes to `DIR/status.txt`
  (`NAME RC TIMEDOUT WALL_MS CPU_MS`; `TIMEDOUT` 1 = CPU limit, 2 = backstop). The ctest resource limits
  (`RLIMIT_FSIZE`, `RLIMIT_CPU`, descriptors, scratch quota) are set by the real `main` in each child, as in v1.

No allocation: static buffers (the list is read into a 4 MiB static buffer **before** the first `fork`, because a child
that exits closes its copy of an input stream and moves the shared file offset; the status file is opened, appended
and closed per line, so no child inherits it) and one `mmap` for the reach bitmap. At most 131071 mutants per module
(`RIGOR_SCHEMA_MAX`); a module with more fails its schema action loudly.

`schema_run.py` turns each result into the record `tool.py linkrun` stores (`tool.normalise_rc`, `normalise_results`
are used from `tool.py` itself): `{"rc", "timed_out", "results"}`, so a kill is classified by one definition on both
sides (`schema_compare.classify`, the rule of `mutants_verdict.outcome_of_run` without the baseline-id cross-check).
Wall and CPU times are never part of a record; they go to the timing file, which no other action reads.

## What the report says, and the comparison

Per mutant: `status` (`eligible`, `ineligible` + reason, `schema-unviable`), its schema runs per test (a record,
`{"unreached": true}`, `{"killed_by": TEST}`, `{"left_to_v1": TEST}` or `{"limit_by": TEST}`), `schema_class`, its
`standalone` compile if it had one (`status`, `hash`, the compiler's `detail` of an unviable one, `o0`, and `v1`: v1's
decision, `live`, `unviable`, `equivalent`, `duplicate` or `unrun`), its `confirm` runs if it went through the v1 path,
and `class`: `killed-assert`, `killed-limit` (T143), `killed-crash`, `survived`, `unreached` (no test executes the site;
only without confirm), `bad-results`. A mutant v1 does not run has no `class`. `unreached` compares equal to v1's
`survived`, `killed-limit` to v1's `killed-crash`.

Safeguards, all in `summary` and all checked by the self-test:

| Field | Meaning |
|---|---|
| (collect fails) | a listed mutant is in no kill batch, in two, in no table, or has no entry for a test; a v1-path mutant lacks a test or is not one v1 runs; a `limit_by` entry without the limit it names; a mutant with a class from the schema runs that the confirm mode does not settle; a mutant outside the schema, or any with `"all"`, without a standalone compile |
| `unclassified` | mutants without a class that v1 would run (0 unless `confirm = "none"`) |
| `killed_limit`, `skipped_after_limit` | rule 1: the `killed-limit` mutants by id; the runs left out after a limit |
| `standalone_compiled`, `killed_without_standalone`, `v1_not_run`, `equivalent_killed`, `transitions` | rule 2: above |
| `not_eligible`, `confirmed` | the mutants outside the schema by reason; the mutants sent through the v1 path by cause |
| `baseline_reproduced` | per test: the reach run's record equals v1's unmutated run |
| `action_baselines`, `action_baselines_differ` | every kill action's own unmutated run of every test it started, compared with v1's too |
| `reach_mismatches` | (mutant, test) pairs where a kill action's baseline and the reach action disagree on reach (a test whose control flow is not deterministic) |
| `kill_runs`, `unreached_pairs`, `skipped_after_kill`, `left_to_v1_pairs`, `confirm_runs` | how the (mutant, test) pairs were spent |

`schema_compare.py compare` lists every disagreement with id, file, line, operator and all records, for the final class
and, apart (`raw`), for the class the schema runs alone gave. v1's side is its class or, for a mutant it does not run,
its verdict (`v1_decisions`, the rule of `mutants_verdict.derive`). Each disagreement names the rule that caused it
(`by_rule`): `limit-final` (the schema's class is `killed-limit`), `no-standalone-compile` (v1 does not run the mutant
and the schema gave it a class), or `neither`. The first two are the owner's decisions of 2026-11-28 and count as
explained; a `neither` is **explained** only when it follows from the construction: v1 ran the `-O0` object of a
mutant the optimiser had folded at `-O2` (docs/mutate.md "Equivalence is checked at -O0 too"). Everything else is
unexplained and fails `--strict`.

## Limits of the engine

* **Undefined behaviour.** The two engines have the same semantics for defined behaviour only. A mutant that makes the
  program read an uninitialised variable can be killed in one build and survive in the other (the stack holds something
  else). The selftest fixture `multi_a.c` is initialised for that reason; the v1 fixture's `int log;` gives such a
  disagreement. A schema kill by a failed check that v1 would not make is not caught by confirm; P003 section 5.3 audits
  it with a sample re-run through the v1 path, which is not built.
* **Speed of the switch.** Every site is an inline load, store and compare; the optimiser can no longer fold a site. Tests
  that spend their time in the mutated module run slower than in v1.
* **Standalone compiles** (T143): only the mutants that go to the v1 path are compiled standalone (with the default);
  the object identity check (`equivalent`, `duplicate`), `unviable` and the confirm runs need those objects.
* **The confirm runs are v1's**, with v1's limits and v1's process handling (until T141: a 5 s minimum, and a timed-out
  run that leaves its test process behind).
* **Reach is dynamic.** A site reached only under a condition the tests do not provide is `unreached`; v1 says `survived`.
* `-Wl,--wrap=main` assumes the test's `main` is a plain definition in a linked object (ctest's `CTEST_SUITE`).
* **Not built from P003 section 5:** the sanitizer pass for survivors (4f), the nightly `schema-divergence` sample, the
  canaries `schema-drops-mutant`, `reach-forged`, `schema-only-survivor`.
