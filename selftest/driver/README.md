# selftest/driver: the grade driver against the farm, by hand

`rigor grade` runs the judges through the BXL script `rules/grade.bxl` in three commands (`first`, `later`, `witness`); the C driver that runs them is
`native/grade/`, and [docs/grade.md](../../docs/grade.md) describes both. These tests need the farm and the pinned Buck2, so they run by hand, not in
`tools/validate.sh`:

```
selftest/canary/pack --only control --keep                    # leaves RUN/control/grade, a grade that passed
selftest/driver/commands GRADE...                             # every action has the words it had with the gate's tools at 64b6e93
FARM=host:port selftest/driver/faults CONTROL_GRADE [CASE...] # break one thing at a time: no answer may be accepted
selftest/driver/broken_tools GATE [CASE...]                   # `rigor grade` with a tool that fails for one file or target: no grade may pass
```

Each prints TAP or a line of counts, and exits 0 when nothing is wrong. `commands` and `faults` write into the kept trees, so a tree must not be
used by two runs at once. `selftest/driver/commands.expected` holds the words of the actions of 64b6e93, taken once from the grades that its first
line names, with the rules of that commit.

The plan (`project//grade/inputs:plan.bzl`) names every file of `grade/inputs` in `inputs`, `plan.bzl` too. Most of them are optional for their
judge, which passes without them, so the script fails when the directory holds other files.

| File | What it does |
|---|---|
| `rules/grade.bxl` | the three commands |
| `rules/grade_open.bzl` | the plan and the inputs, and a judge as an action |
| `rules/grade_product.bzl` | loads the product's packages; the layout that `mutants` is planned from |
| `rules/grade_evidence.bzl` | builds with failures as values |
| `rules/grade_first.bzl`, `rules/grade_later.bzl` | which evidence each judge gets |
| `rules/grade_judge.sh` | runs one judge; fails when the judge did not judge, or an input archive is not the one the driver wrote |
| `commands`, `commands.expected`, `faults`, `broken_tools` | the tests above, against the farm |

What the script does that the gate at 64b6e93 did not:
- A package with a module `x` and a target named `x_structure` does not load, so the product fails. `buckfiles` reserves the name.
- A `select` where a macro takes a plain value: the product counts as not loading. `buckfiles` refuses it too.
- A product package `gate-perf` is graded like any other.
- A name so long that Buck2 cannot write a file (`File name too long`) ends like a farm failure: the event log has no command for either.
- A source file or a `names` key of a catalog that begins with `-` is judged like any other, and can pass.
- A `deps` that names a program of the gate (`gate//native:...`, `project//grade/tools:...`): `buckfiles` and `symbols` refuse it, as any other label of the gate.
