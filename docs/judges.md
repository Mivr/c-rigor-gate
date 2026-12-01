# Judges: a manifest of files in, a `GateResult` out (#359)

Step 4 of Phase 1 of #349 (`docs/design/grade-graph.md`, sections 2.4 and 7). Every step of `rigor grade` is split in
two:

- the **planner**, on the driver side: it may read the `Grading`, run Buck2, query, build and copy evidence, and decide
  NOT_RUN from the status of earlier gates;
- the **judge**: a function of the files its manifest names. No Buck2, no git, no clock, no environment, no randomness,
  and it writes nothing. Its result is the gate's `GateResult` without the driver's metadata.

`rigor grade` still calls the judges in process (graph step 9 turns each into a Buck2 action). Part (a), this page:
`contract`, `suppressions`, `buckfiles`, `semantic-suppressions`, `symbols`, `layering`, `decoupling`, `build`,
`structure`, `mode-divergence`, `applicability`, `tests-release`, `tests-san`, `tests-msan`, `tests-tsan`, `tests-stub`.
Part (b), a later PR: `fuzz`, `sim`, `oracle`, `perf`, `mutants`, `witness-tests`, `mutants-witness`. `clone`,
`assemble` and `toolchain` are what the driver did, not a judgement of evidence; they stay driver steps.

## The interface (`gate/rigor_lib/judge_io.py`)

A judge is a module with:

- `GATES`: the gate ids it judges (`tests_judge` judges `tests-release` and `tests-san`; the gate comes from the
  manifest);
- `ROLES`: `{role: REQUIRED | OPTIONAL}`;
- `judge(manifest)`: returns a `GateResult`, `None` (NOT_RUN), or `(GateResult, {name: bytes})` when the module declares
  `OUTPUTS` (files it makes for later gates: the applicability table).

The manifest is canonical JSON:

```json
{"schema": 1, "gate": "symbols", "inputs": {"facts": "/w/facts", "libc": "/w/libc.symbols", "libc_android": null,
 "policy": "/w/inputs/product/policy.toml", "third_party": "/g/third_party", "threads": "/w/judges/symbols.threads.json"}}
```

Its roles must be exactly the judge's, a REQUIRED role must have a path, and only an OPTIONAL one may be null. A path
names a file or a directory (the facts directory, the results of one mode). A relative path is taken from `--root`
(default: the working directory). A manifest that does not fit is an internal error.

`judge_io.merged(result, driver)` puts the driver's metadata beside the judge's: nested dicts are merged, and a key both
set is an internal error, so a judge can never be overwritten silently.

## How `rigor grade` calls a judge (`grade_judge.py`)

The planner writes what it learned from Buck2 into a plan file, `<work>/judges/<gate>.<name>.json`, and calls
`grade_judge.run(g, module, roles, driver)`. That writes the manifest to `<work>/judges/<gate>.json`, reads it back,
judges, and merges the driver's metadata. The manifest is the only way in: a judge cannot see the `Grading`.
`<work>/judges/` is cleared with the rest of `--work` at the start of a grade and stays afterwards as the record of what
each gate judged. Result files are byte-identical to the ones before #359.

| Gate | Judge module (closure) | Roles | Plan file | Driver metadata |
|---|---|---|---|---|
| `contract` | `contract_judge` (`judge_contract`) | task, gitfacts | | |
| `suppressions` | `suppressions_judge` | gitfacts, approvals (resolved), product | | |
| `buckfiles` | `buckfiles_judge` | view (the product files of the tree), plan, product, gitfacts, third_party | `product_paths` | |
| `semantic-suppressions` | `semantic_judge` | facts, policy, third_party | | facts build: target and action counts |
| `symbols` | `symbols_judge` | facts, policy, libc, libc_android?, threads, third_party | `threads`: `declared` {test: bool} or `error` | as above |
| `layering` | `layering_judge` | architecture?, facts?, policy?, third_party? (all null: `no-architecture`) | | as above |
| `decoupling` | `decoupling_judge` | config?, architecture?, baseline?, tree?, plan?, gitfacts?, facts? (config null: `not-applicable`) | `product_paths` | as above |
| `build` | `build_judge` | status | query, targets, per mode exit code and outcome of each target | action counts, stderr tails |
| `structure` | `structure_judge` | policy, plan, tree, structure? | every, modules, built, header-only headers | action counts, exit code, stderr tail |
| `mode-divergence` | `modes_judge` | plan, release?, san?, msan?, tsan?, release_\<mode\>? | release, existing twins, msan-blocked labels, built | per build: action counts, exit code, stderr; sums |
| `applicability` | `applicability_judge` (output `table`) | facts, structure, policy, third_party, plan | `sourced` | `table` (where the driver wrote it) |
| `tests-release`, `tests-san` | `tests_judge` (`judge_tests`) | task, results, expected, previous?, approvals | | |
| `tests-msan`, `tests-tsan` | `sanitizer_tests_judge` (`judge_tests_sanitizer`) | task, plan, release, results, expected, approvals | attributes, msan blockers, build (exit code, start-up CHECK, outcomes) | action counts |
| `tests-stub` | `tests_stub_judge` | task, release?, san?, expected, previous | | |

The third-party lists reach a judge as the `third_party` role (in a grade, the gate checkout's `third_party/`), never
through a path derived from `__file__` (#373). The `mode-divergence` comparison moved from `facts_modes.py` (the scan,
which runs inside the `[calls]` action and loads `cscan` by path) to `modes_compare.py`, so its judge closure holds no
`importlib` (#372).

## `rigor judge`

```sh
gate/rigor judge GATE --inputs MANIFEST --out RESULT [--root DIR] [--output NAME=PATH]
```

Exit 0 PASS, 1 FAIL, 1 and no result file for NOT_RUN, 2 for an internal error (which leaves an `internal-error`
result for the gate, as a grade records it). `judge_io.main(module, argv)` is the same command for one judge module,
which is how graph step 9 runs it over the module's closure:

```sh
python3 -I -S -B -c "import sys; sys.path[:0] = [sys.argv[1]]; ..." <closure>/gate structure_judge --inputs ... --out ...
```

## How it is checked (`gate/tests/test_judges.py`)

- **Golden.** `gate/tests/fixtures/judges/<canary>/` holds the evidence of a real grade of that canary, recorded with
  `tools/judge_cases.py` from a scratch kept by `canaries/runner.py --keep` on the farm image: the files each judge
  read, at their paths under `--work`, the third-party lists, the manifests with relative paths
  (`manifests/<gate>.json`), and the results (`expected/<gate>.json`, `outputs/`). The recorder refuses a result whose
  findings differ from the grade's `results/<gate>.json`, or whose metadata is not part of it. `control` covers every
  judge green; 16 other canaries add a red case for every judge (`build-failed`, `recursion`, `inline-asm`,
  `mode-divergent-code`, `interface-changed`, `undeclared-edge`, `threads-undeclared`, `level-key-obsolete`,
  `test-passes-on-stub`, ...) and the paths `header-only-kit` and `stub-green` take. Every judge must have a green and a
  red case.
- **R3, a hostile process.** Each case runs three more times as step 9 will run it: `python3 -I -S -B` (once
  `-P -S -B` with an explicit `PYTHONHASHSEED`) over a directory that holds only the judge's `rigor_py_closure`, in a
  working directory that holds a `json.py`, `os.py` and `rigor_lib/` that exit when imported, under another `TZ`,
  locale, `HOME`, `TMPDIR`, `PYTHONPATH` and stray `BUCK2_*` variables. The bytes must be the recorded ones every time.
- **Purity.** No judge closure holds a module of the grade driver (`grade*.py`, `toolchain_verify`), and no judge module
  imports `time`, `datetime`, `random`, `subprocess`, `socket` or reads `os.environ`, `getenv` or the working directory
  (`judge_io` alone takes the working directory as the default `--root`).
- **The interface.** Roles, malformed manifests, relative paths, merging, NOT_RUN, internal errors, and that a grade
  reads back the manifest it wrote.

## Adding a judge (part (b), and every new gate: Q7)

1. Move the judgement of the step into `<gate>_judge.py`: `GATES`, `ROLES`, `judge(manifest)`. Every input is a role;
   whatever the planner learned from Buck2 goes into a plan file.
2. The step keeps its Buck2 work and its NOT_RUN rules, writes the plan with `grade_judge.write_plan` and calls
   `grade_judge.run` with the driver's metadata.
3. Add the `rigor_py` target and point (or add) its `rigor_py_closure` in `gate/rigor_lib/BUCK`; add the module to
   `judge_cmd.JUDGES`.
4. Record a green and a red case with `tools/judge_cases.py` from a kept grade on the farm image.
5. Show that the result files of the canary pack are byte-identical to `main`'s (apart from `seconds` and action counts).

## Not covered

- The closures of `judge_contract`, `judge_suppressions` and the tests judges still hold `gitrun` and `approvals`
  (`ssh-keygen`), through `contract` and `tests_gate`, which carry their own command-line front ends; the judges never
  call them (#373 item 2).
- NOT_RUN on an earlier gate's status is still decided by the planner; step 9 passes the prerequisite's result to the
  judge action instead.
- The judges still run in process; nothing is cached yet (step 9).
