# Judges: a manifest of files in, a result out

Every gate that judges evidence, from `contract` to `mutants-witness`, is split in two:
- the **planner**, the driver and the script `rules/grade.bxl` ([grade.md](grade.md), "How a grade runs"): it asks Buck2, builds the evidence, and decides from the gates before it whether the gate runs;
- the **judge**, a function of the files that its manifest names. It has no Buck2, no git, no clock, no environment and no randomness, and writes nothing but its result.

`clone`, `assemble` and `toolchain` are what the driver did, and not a judgement of evidence. The driver writes their results itself.

## `rigor judge`
```sh
gate/rigor judge GATE --inputs MANIFEST --out RESULT [--root DIR] [--output NAME=PATH]
```
Exit 0 is PASS, 1 is FAIL, 1 without a result file is NOT_RUN, 2 is an internal error, which leaves an `internal-error` result for the gate.

The manifest is JSON:
```json
{"schema": 1, "gate": "symbols", "inputs": {"facts": "/w/facts", "libc": "/w/libc.symbols", "libc_android": null,
 "policy": "/w/policy.toml", "ram_budget": null, "scopes": null, "third_party": "/w/third_party",
 "threads": "/w/symbols.threads.json"}}
```
A role names a file or a directory. The roles must be exactly those of the judge, and only an optional one may be `null`. A relative path is taken from `--root` (the working directory by default). A manifest that does not fit is an internal error. The roles of every judge, and which are
required, are the table in `native/src/gates.c`. Common ones:

| Role | Is |
|---|---|
| `task` | `TASK.toml`. The judge reads the role in it: in `test-author` the gates `fuzz`, `sim`, `oracle`, `perf` and `mutants` are not applicable. |
| `policy`, `product`, `expected`, `previous`, ... | the gate-owned files of the product. |
| `ram_budget` | `ram-budget.toml` of `symbols`, or `null` when the product has none. A judge reads no file that its manifest does not name, also none beside another role (#432). |
| `scopes` | `scopes.toml` of `symbols` (the module kinds, #483), or `null` when the product has none: then no kind rule applies. |
| `gitfacts`, `approvals` | what `clone` read from git and verified ([grade.md](grade.md), "Git facts and resolved approvals") |
| `plan`, `status`, `threads` | what the planner learned from Buck2: the targets, the modes, what was built and what was not |
| `facts`, `structure`, `results`, `reports`, ... | the evidence, as a directory |
| `third_party` | the label lists of `third_party/` |
| `head` | only for `mutants-witness`: the result of the head's `mutants` |

The planner may call a judge's functions to decide what to build. The judge decides again from its files, so the findings are always the judge's.

## A judge in a grade
`rules/grade_open.bzl` declares each judge as an action over its manifest (`rules/grade_judge.sh`). It runs on a worker that has nothing but the declared inputs, so a file that nobody declared is not there. The action writes the exit code, the log and the result, and succeeds for PASS, FAIL, NOT_RUN and an
internal error alike, so the same inputs give the same cached judgement. Anything else fails the action, which Buck2 does not cache. What a cached judgement is worth: [trust.md](trust.md), "Judge results from the action cache".

The driver reads the judgement and refuses one of another gate, of another shape, or whose exit code, status and findings disagree. Then it adds its own metadata (seconds, action counts, Buck2's messages), never over a key that the judge set, and applies the baseline.

File names that Buck2 cannot hold (a backslash, an emoji) reach a judge inside an archive: the canary `odd-file-names`.

## How deep a BUCK file may nest
The gate sets the limit (#497), so the answer depends on the file alone: a `BUCK` file nests at most 64 levels. It nests deeper when its syntax tree is more than 64 nodes high below the module, when it opens more than 64 brackets at once, or when it indents more than 64 levels. Every judge and command that reads the file counts it this way and gives the same answer, with the line where the first limit is crossed (no column): `buckfiles` and `rigor buckfiles` a `parse-error` with `line` and `reason` (`nests deeper than 64 levels`), `decoupling` and the frozen check of `rigor gitfacts` an internal error `PATH: line N nests deeper than 64 levels`. Behind the three, the parser stops after 2048 nested rules, which no file within the limits reaches, so its own stack stays bounded.

## Adding a judge
1. Write the judgement as a function of its files in `native/src/<gate>_judge.c`, and add it with its roles to `native/src/gates.c`. Every input is a role, and what the planner learns goes into a plan file.
2. Declare the action in the script: `rules/grade_first.bzl` or `rules/grade_later.bzl`. Put the gate into `gate/order.txt` and into the driver's list of turns (`native/grade/turns.c`).
3. Add a canary for every rule, red for that rule only, and a green control ([canaries.md](canaries.md)), and a tripwire for the gate or a line that says why it can have none ([tripwires.md](tripwires.md)). `selftest/files.sh` asks for it.
4. Grade the whole pack before and after with `--keep`. Nothing else may change.
