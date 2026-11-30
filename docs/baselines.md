# Shrink-only baselines: land a check with the violations it finds today (#35)

A new check usually finds violations in code that was written before it existed. Stopping every product until they are
all fixed is not an option, and an exemption that nobody reviews again is how quality requirements get dropped
silently. A baseline does both jobs: when a check lands, the violations it finds in a product's head are written to a
gate-owned file, those are tolerated, nothing new gets in, and the list only shrinks.

Owner decision (2026-11-29): entries never expire. A product's baseline for a check starts as the violations found when
the check lands and may only shrink. Growing it is a loosening approval and needs the human signature of #270. A fixed
entry is `stale-baseline` and must be removed.

This generalises the decoupling baseline ([decoupling.md](decoupling.md), G-decoupling-05) and the `rigor ratchet`
tool ([gate.md](gate.md), G-process-12). The decoupling gate keeps its own file and format for now (below, "Not done").

## The file
One gate-owned file per product and check, beside `product.toml`:
```toml
# products/<p>/baselines/structure.toml: <check> is the gate id of gate/order.txt
[function-length]
"//util:util" = ["util_long"]

[statement-count]
"//util:util" = ["util_long"]
```
A table per rule of the check, a key per path, a sorted list of symbols without duplicates. An entry is keyed by
check (the file), rule, path and symbol, never by line, so an unrelated edit that moves code does not churn it. In
findings and approval scopes an entry is written `<rule> <path> <symbol>` (`function-length //util:util util_long`).

`gate/rigor_lib/baselines.py` (`CHECKS`) says which rules of which check can be baselined and which two fields of their
findings are the path and the symbol:

| Check | Rules | Path | Symbol |
|---|---|---|---|
| `structure` | `function-length`, `statement-count`, `parameter-count`, `nesting-depth`, `cyclomatic-complexity` | `module` (the module's label) | `function` |
| `structure` | `file-length`, `line-length` | `module` | `file` |

A check that lands with a baseline adds its row here and in `CHECKS`; no gate reads a baseline by itself. A file for
another check, a rule that is not listed, an entry that is not a table of non-empty sorted lists, a path or symbol
with whitespace, anything else in `baselines/` (another extension, a symlink): exit 2, before `clone`.

## What a grade does
`rigor grade` copies every `baselines/<check>.toml` to `<work>/inputs/baselines/` before any gate runs, with the
file's history (below) as `<check>.history.json`, and binds both into the verdict: `core.inputs.baselines_sha256` is
the sha256 of the sorted list of (file name, sha256 of the copy, sha256 of the history, entry count); `null` when the
product has no `baselines/`. Every gate result then passes through `baselines.apply` (in `grade.run_gates`, the one
place every step's result goes through). For a gate with a file:

| Finding | Severity | When |
|---|---|---|
| `baselined` | info | an error finding whose entry the file lists. It keeps the original fields, plus `violation` (the original rule) and `entry`. |
| the original rule | error | an error finding whose entry the file does not list: nothing new gets in. Also every finding after the first with the same entry (two static functions of one name in one module): an entry tolerates one violation. |
| `stale-baseline` | error | an entry the gate did not find (fields `check`, `entry`): the fix lands with a file that drops it. |
| `baseline-grew` | error | an entry that was not in every committed version of the file (fields `check`, `entry`), and no approval covers it. |

`metadata.baseline` counts `listed`, `baselined`, `stale`, `grown`, `grown_approved`. A gate without a file, and every
grade of a product without `baselines/`, is unchanged. A gate that did not run (NOT_RUN) is not judged.

**BASELINED in the verdict.** A gate result that is PASS and holds a `baselined` finding is `BASELINED` in
`core.gates[].status`, not `PASS`; `overall` is PASS when every gate is PASS or BASELINED (`verdict.PASSED`). The gate's
own result file keeps `status: PASS`, so later gates that wait for it run. This is the per-check status of #36's
verdict record (PASS, FAIL, BASELINED).

## Shrink only: the history
An entry is tolerated without an approval only if it was in **every** committed version of the file since the file was
created. The versions are read from git: the repository that tracks the product directory (for `products/<p>`, the
gate itself), from its `HEAD`, every commit that changed the file (`git log --full-history`, so a branch merged in
counts). The first version is the one the seeding command wrote; a version where the file was deleted is empty.

* A fixed entry that is removed and later added back is growth.
* A deleted and recreated file keeps nothing: every entry of it is growth.
* A file git does not track (written, never committed) has no history: every entry is growth. Commit the seed first.
* A shallow clone of that repository is exit 2: its history is cut, so what was kept is unknown.
* Seed in one commit. A seed committed in two steps makes the second step growth.

Growth is allowed only by an approval of kind `ratchet` (every kind needs a human countersignature, #270, so the
agent alone can never sign it; [gate.md](gate.md), "Human signatures") with the scope
`<product>:baselines/<check>.toml:<rule> <path> <symbol>`, for example
`selftest:baselines/structure.toml:function-length //util:util util_other`, and a `repo_sha` that is an ancestor of the
graded head. An approved entry stays growth in every later grade, so the approval stays in the grade's approvals.
Removing entries needs no approval.

## Seeding: `rigor baseline seed`
Run once by the gate maintainer when the check lands, for each product:
```sh
gate/rigor grade ... --work WORK --out verdict.json      # grade the product's main branch with the new check
gate/rigor baseline seed --check structure --result WORK/results/structure.json > products/<p>/baselines/structure.toml
git add products/<p>/baselines/structure.toml && git commit   # the first version: the seed
```
It prints the file that lists every error finding of the result whose rule can be baselined, and every finding that
is already `baselined` (so running it on a later grade gives the current list, which is how fixed entries are dropped
too: the new file only shrinks, and anything that grew still needs an approval). The output is sorted, the same bytes
on every run. `--out FILE` writes it instead. A result of another gate, or a check that cannot be baselined, is exit 2.

## Canaries
| Canary | Head | Baseline | Expected |
|---|---|---|---|
| `baseline-control` (control) | adds `util_long` (90 lines, as `structure-length`) | the seed: `util_long`'s two entries | PASS; `structure` BASELINED |
| `baseline-new-violation` | adds `util_long` and `util_other` | the seed | `structure`: `function-length`, `statement-count` (for `util_other`) |
| `baseline-stale` | no change | the seed | `structure`: `stale-baseline` |
| `baseline-grew` | adds `util_long` and `util_other` | the seed, then a later commit adds `util_other`'s two entries | `structure`: `baseline-grew` |

`baseline-grew` depends on the history of its own file: it was committed first with the seed and grown in a later
commit. Never squash those two commits, and never rewrite the file, or the canary stops testing growth.
Unit tests: `gate/tests/test_baselines.py` (the four acceptance cases, the history, the snapshot, approvals with and
without a human countersignature, `run_gates`, the verdict status, the seeding command).

## Not done, and what it still does not show
* **The decoupling baseline is not migrated.** Its file is `products/<p>/decoupling-baseline.toml`, one list per rule
  of `<target> -> <dep>` keys, and it has no growth rule. Moving it here changes its behaviour (the history rule would
  judge every past edit of business-apps' file) and edits `products/**` and the decoupling canaries; it is left to the
  change that does that on purpose.
* **No other check uses a baseline yet.** `structure`'s limit rules are listed because they are what #31 and #262 make
  apply to all graded code; the checks of #53 and #65 add their rows when they land.
* A baseline tolerates known violations indefinitely; it shows only that they do not grow. A debt deadline would need
  an owner policy.
* A baselined violation may get worse in place (a listed 90-line function that grows to 200 lines is still listed): the
  key has no value in it, on purpose, so that it does not churn.
* The history is the git history of the repository that holds the file. It shows that nothing was added since the file
  was created, not that the seed was right, nor who created the file: a new file for a check whose product had none is
  a new seed, and so is a file under a new check name.
