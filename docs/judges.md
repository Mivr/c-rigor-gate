# Judges: a manifest of files in, a `GateResult` out (#359)

Step 4 of Phase 1 of #349 (`docs/design/grade-graph.md`, sections 2.4 and 7). Every step of `rigor grade` is split in
two:

- the **planner**, on the driver side: it may read the `Grading`, run Buck2, query, build and copy evidence, and decide
  NOT_RUN from the status of earlier gates;
- the **judge**: a function of the files its manifest names. No Buck2, no git, no clock, no environment, no randomness,
  and it writes nothing. Its result is the gate's `GateResult` without the driver's metadata.

`rigor grade` calls the judges in process; with `--engine graph` the judges up to `tests-stub` are Buck2 actions
(#364, below, "As an action"). Part (a): `contract`,
`suppressions`, `buckfiles`, `semantic-suppressions`, `symbols`, `layering`, `decoupling`, `build`, `structure`,
`mode-divergence`, `applicability`, `tests-release`, `tests-san`, `tests-msan`, `tests-tsan`, `tests-stub`. Part (b):
`fuzz`, `sim`, `oracle`, `perf`, `mutants`, `witness-tests`, `mutants-witness`. `clone`, `assemble` and `toolchain`
are what the driver did, not a judgement of evidence; they stay driver steps.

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
| `fuzz` | `fuzz_gate` (`judge_fuzz`) | task, plan?, policy?, applicability?, facts?, results?, regressions? | query, targets, those that did not build | action counts, exit code, stderr tail |
| `sim` | `sim_judge` (`judge_sim`) | task, plan?, policy?, facts?, results?, spec?, regressions?, salt?, applicability? | query, targets, those that did not build, tier | as above |
| `oracle` | `oracle_judge` (`judge_oracle`) | task, plan?, policy?, bundle?, normalise?, excluded?, results? | replay: ok, failed or none | action counts, exit code |
| `perf` | `perf_targets_judge` (`judge_perf`) | task, policy, perf?, plan?, results? | the copied `perf.jsonl` of each target, or null | action counts, exit code, stderr tail |
| `mutants` | `mutants_judge` (`judge_mutants`) | task, policy, perf?, plan?, reports?, perf_results?, approvals?, head? | the layout (`mutants_plan`), tier, product cell, modules built and what became of them | action counts, chunks, retries, exit code, stderr tail, package hash |
| `witness-tests` | `witness_judge` (`judge_witness_tests`) | task, policy, gitfacts, witness?, plan, status?, expected?, approvals?, release?, san? | the head's layout, the witness manifest's hash, equal to the head; the witness build's status | the build's action counts (no stderr: it quotes the witness) |
| `mutants-witness` | `mutants_judge` (`judge_mutants`) | as `mutants`; `head` is the head's `mutants` result | as `mutants`, and from `witness-tests`: judged, same, equal to the head | as `mutants`, without stderr |

In role test-author `fuzz`, `sim`, `oracle`, `perf` and `mutants` are not applicable: the judge reads the role from the
`task` (`role_judge`), and the planner, which reads it too, builds nothing. The planner may call a judge's pure
functions to decide what to build (`fuzz_gate.load_policy`, `mutants_plan.plan`, `witness_judge.scope_findings`,
`mutants_judge.witness_modules`); the judge decides again from its files, so the findings are always the judge's.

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

## As an action (`--engine graph`, #364)
Stage J1 of the graph engine (docs/grade.md "Engines") judges each gate up to `tests-stub` with the rule `rigor_judge`
(rules/grade_graph.bzl) over the judge's `rigor_py_closure` and its manifest's files, which the action lays out at
`<role>/<name>` in its input directory from a layout document (`judge_io.lay_out`; `graph_judges`; the closures are
`graph_judges.CLOSURES`). The action runs the module with
`judge_io.action` instead of `main`: every outcome is a document (`{"outcome": "result", "result": ...}`, `not-run`, or
`error` with the text the in-process grade records, `judge_io.error_text`), the exit is 0, and every declared output is
written (empty when the judge made none), so the action is cached whatever the judgement. `judge_io.read_judgement`
reads it back for the driver, which merges its metadata as `grade_judge.run` does. `gate/tests/test_graph_engine.py`
runs every golden case of part (a) through the rule's own entry over the closure alone and a laid-out input directory,
and requires the recorded bytes.

## How it is checked (`gate/tests/test_judges.py`)

- **Golden.** `gate/tests/fixtures/judges/<canary>/` holds the evidence of a real grade of that canary, recorded with
  `tools/judge_cases.py` from a scratch kept by `canaries/runner.py --keep` on the farm image: the files each judge
  read, at their paths under `--work`, the third-party lists, the manifests with relative paths
  (`manifests/<gate>.json`), and the results (`expected/<gate>.json`, `outputs/`). The recorder refuses a result whose
  findings differ from the grade's `results/<gate>.json`, or whose metadata is not part of it. `control` covers every
  judge green; 16 other canaries add a red case for every judge (`build-failed`, `recursion`, `inline-asm`,
  `mode-divergent-code`, `interface-changed`, `undeclared-edge`, `threads-undeclared`, `level-key-obsolete`,
  `test-passes-on-stub`, ...) and the paths `header-only-kit` and `stub-green` take. Part (b) adds `control-b` and
  `stub-green-b` (every judge of part (b) green, and not applicable), `fuzz-green`, `fuzz-crash`, `sim-green`,
  `sim-crash`, `oracle-green`, `oracle-divergence`, `perf-class-exceeded`, `weak-test`, `witness-test-fails`,
  `witness-survivor` and `witness-copy-skipped` (the witness built, equal to the head, and one module equal to the
  head's). Every judge must have a green and a red case.
- **R3, a hostile process.** Each case runs three more times as step 9 will run it: `python3 -I -S -B` (once
  `-P -S -B` with an explicit `PYTHONHASHSEED`) over a directory that holds only the judge's `rigor_py_closure`, in a
  working directory that holds a `json.py`, `os.py` and `rigor_lib/` that exit when imported, under another `TZ`,
  locale, `HOME`, `TMPDIR`, `PYTHONPATH` and stray `BUCK2_*` variables. The bytes must be the recorded ones every time.
- **Purity.** No judge closure holds a module of the grade driver (`grade.py`, `grade_build`, `grade_checks`,
  `grade_context`, `grade_judge`, `grade_pipeline`, the grade steps, `toolchain_verify`), and no function of any module
  of any judge closure, nor its module level, imports or uses `time`, `datetime`, `random`, `subprocess`, `socket` or
  reads `os.environ`, `getenv` or the working directory (#395). The only exemptions are named functions
  (`EXEMPT`), each with the reason no judgement runs it; a module that has them may import `subprocess` for them alone:
  - `approvals._ssh_keygen`: signature verification, which only `clone` runs (judges read the resolved file);
  - `cscan.read_relro`, `read_data`, `read_symbols`: `nm` and `readelf` inside the fact action;
    `cscan.OutputRoot.of_working_directory`: the root of that action; `OutputRoot` refuses to be built without a base
    anywhere else (#403);
  - `gitrun.git_environment`, `gitrun._run`, `grade_tree.clone`, `grade_tree.read_blobs`: git, in `clone` and
    `rigor approvals resolve`;
  - `judge_io._resolved`: the working directory is the default `--root` of `rigor judge`, read only for a relative
    path; `rigor grade` writes absolute paths, so an in-grade judgement never reads it (#403).

  Loading every judge module with `os.getcwd` and `subprocess` replaced by a refusal must succeed, so no exempt code
  runs at import. A test shows that a read of `os.environ` added to `approvals.load_resolved` or
  `cscan.source_refusals`, which judges do call, is refused.
- **The interface.** Roles, malformed manifests, relative paths, merging, NOT_RUN, internal errors, and that a grade
  reads back the manifest it wrote.

## Adding a judge (every new gate: Q7)

1. Move the judgement of the step into `<gate>_judge.py`: `GATES`, `ROLES`, `judge(manifest)`. Every input is a role;
   whatever the planner learned from Buck2 goes into a plan file.
2. The step keeps its Buck2 work and its NOT_RUN rules, writes the plan with `grade_judge.write_plan` and calls
   `grade_judge.run` with the driver's metadata.
3. Add the `rigor_py` target and point (or add) its `rigor_py_closure` in `gate/rigor_lib/BUCK`; add the module to
   `judge_cmd.JUDGES`.
4. Record a green and a red case with `tools/judge_cases.py` from a kept grade on the farm image.
5. Run the whole canary pack on the farm image at `main` and at the change (`selftest/canaries.sh --keep`), and compare
   the two with `tools/pack_compare.py OLD NEW`: every result file and verdict must be equal. Two runs that are empty or
   hold different canaries or files are refused (exit 1). It makes equal only what differs between any two runs of the
   same code, only where it lives:
   - under a result's or a verdict's `metadata`, at any depth: `seconds`, `executed_actions`, `cached_actions`,
     `stderr_tail` (Buck2's timestamps, build ids, and which of several parallel failures it printed first) and the
     scratch directory's name in any string;
   - the gate's own files (`gate/...`) in `metadata.manifest` of the `assemble` result and in
     `metadata.gate_metadata.assemble.manifest` of a verdict, which differ by construction;
   - the verdict's top-level `core_sha256`, a hash over `core`, whose inputs hold the commits;
   - everywhere, the commit ids each canary builds anew every run (`head`, `base`, `merge_base`) and the gate's
     `gate_sha`, replaced by their names. They are read per grade (`<canary>/grade/` with `verdict.json`,
     `<canary>/control/` with `control.json`), and a grade must hold one id per name: a verdict that binds another
     head than its grade cloned is a difference (#403).

   `gate`, `status`, every finding and the verdict's `core` are compared exactly apart from the commit ids.

## Not covered

- Some judge closures hold functions that can start a process: `gitrun`, `approvals` (`ssh-keygen`) and `grade_tree`
  through `contract` (the role of the task) and `gitfacts`, and `cscan` (`nm`, `readelf` inside the fact action)
  through `mutants_gate`, `decoupling` and `structure`. Judges call the pure functions of `approvals` and `cscan`
  (`load_resolved`, `approval_lookalike_findings`, `source_refusals`, `lex`, `output_tree`), never the exempt ones
  (#373 item 2, #395); splitting those modules would take them out of the closures.
- NOT_RUN on an earlier gate's status is still decided by the driver, in both engines: the graph engine's step of each
  gate applies the in-process step's conditions to the statuses before it (docs/grade.md "Engines"). Passing the
  prerequisite's result to the judge action needs the baseline step as an action too (`rigor_baseline`, part (b) of
  #364), since a status after the baseline step is what later gates read.
- Under the default engine the judges still run in process; with `--engine graph` the judges of part (b) do too, until
  part (b) of #364.
