# Problem classes and the check backlog

The gate is heading for one verdict: a product passes when every check that applies to it passes. This folder is the
list those checks are drawn from.

| File | What it is |
|---|---|
| [catalog.md](catalog.md) | 538 classes of non-functional problem in 31 families, each with the rule that removes it by construction or the cheapest check that detects it, and the evidence behind it. `catalog.csv` is the same rows as data. |
| [gate-status.md](gate-status.md) | For every class: covered, partial, gap or outside the gate on `main` at `b100f9c`, and the issues that close it. `gate-status.csv` is the same as data. |

Which gate covers which class is `gate/check-classes.toml`: each gate names its kind of evidence and the classes it claims, and every verdict
carries them as `core.checks` and `core.classes` ([grade.md](../grade.md), "The checks and the classes they cover"). A gate that covers a class only
in part claims it under `scoped`, with a text that says where the claim holds; in `core.classes` such a class keeps that `scope` beside its label, so it
never reads as the full claim, and an unscoped claim that passes wins over it. `selftest/check_classes.sh`
checks that every id there, scoped or not, is a row of `catalog.csv`.

Class ids such as `MEM-18` are stable, and everything is linked by them:

- a class's definition is at `catalog.md#mem-18`, and its id there links to its status row;
- its status and the issues that close it are at `gate-status.md#mem-18`, and its id there links back to the definition;
- every issue links each class it names to both rows.

Where the work is tracked: the [roadmap issue](https://github.com/Mivr/c-rigor-gate/issues/6) links 23 epics and 260 check issues, one
per mechanism. The 85 classes no code gate can decide are listed in [#30](https://github.com/Mivr/c-rigor-gate/issues/30).

Both documents are version 0.1 (2026-11-28). The status table is a reading of the gate's code, not a test of it.
