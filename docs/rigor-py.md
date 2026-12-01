# The module graph of `gate/rigor_lib` (#360)

Step 5 of Phase 1 of #349 (`docs/design/grade-graph.md`, section 2.5). A judge that runs as a Buck2 action must be
keyed on exactly the Python modules it imports, and must fail if it imports anything else. This page describes the
graph, the rules and the checks. `rigor grade` still runs its judges in process (step 4, #359, [judges.md](judges.md));
step 9 runs each closure as the judge's Buck2 action.

## The graph: `gate/rigor_lib/BUCK`

Every module of the library is the source of exactly one `rigor_py` target (`rules/rigor_py.bzl`):

```
rigor_py(name = "layering_os", deps = [":findings", ":layering"])
rigor_py(name = "approvals", deps = [...], resources = ["//gate:human_signers"])
```

- `deps` are the modules it imports, including imports inside functions. `tools/pydeps.py --check` requires them to
  equal the imports.
- `resources` are the gate files it opens through a path derived from `__file__`. They are `rigor_resource`
  targets: `//gate:allowed_signers`, `//gate:human_signers`, `//gate:order` (`gate/BUCK`), `//third_party:lists`
  (`ALLOWED_LABELS`, `ALLOWED_TEST_LABELS`, `RESERVED_PREFIXES`) and `//third_party/lvgl:lists` (`LIFETIME_EXPORTS`,
  `LIFETIME_TYPES`, `REGISTRATION_CALLS`). A missing third-party list reads as "no list", not as an error
  (`facts_third_party.load_lifetime`), so a unit test requires every such file under `third_party/` to be a declared
  resource.
- An import cycle is one target with several `srcs`. Today there is one: `grade_cycle` (the five grade-step modules
  `grade_checks`, `grade_decoupling`, `grade_mutants`, `grade_sanmodes` and `grade_steps`, which import each other;
  `witness_scope` left it in #359, when the pure half of `grade_mutants` became `mutants_plan`). A module that leaves the cycle gets its own target again: pydeps does not see a group that is
  larger than its cycle.
- The package's `__init__.py` belongs to every module, because importing any of them runs it.
- The `export_file` targets (`cscan.py`, `structure_scan.py`, ...) stay as they were; the fact and structure rules
  use them.

## The closure: `rigor_py_closure`

```
rigor_py_closure(name = "judge_layering", main = ":layering_check")
```

The rule lays out every file of the transitive closure of `main` (modules, `__init__.py`, resources) at its path in
the cell, in one `copied_dir`. That directory is the whole input set of the action that uses it. A copy, not a
symlink tree: `gate/rigor` and `approvals.py` resolve `__file__` with `realpath`, which would leave a symlink tree.
The rule also writes the list of files (`[manifest]`, used by the `aquery` test) and runs one action on RE:

```
/usr/bin/env python3 -I -S -B -c <import program> <closure>/gate <stamp> rigor_lib.layering_check
```

It imports the main modules with nothing but the closure and the standard library on `sys.path`, and writes the
worker's `sys.version` and the loaded modules. The execution platform has `local_enabled = False`, so a module missing
from the closure is an `ImportError` on the worker. It fails closed; it is never a stale hit. `RigorPyClosureInfo`
(`tree`, `root`, `modules`, `manifest`) is what `rigor_judge` will take as its `impl` in step 9.

The closures are named after the gates (`judge_layering`, `judge_structure`, `judge_tests`, ...). Since #359 the main of
each closure of part (a) is its judge module (`layering_judge`, `structure_judge`, `tests_judge`, ...; judges.md), and
`judge_build`, `judge_decoupling`, `judge_mode_divergence` and `judge_tests_sanitizer` are new. The comparison of
`mode-divergence` left `facts_modes` (which loads `cscan` through `importlib` inside its action) for `modes_compare`, so
its judge has a closure (#372). Part (b) points `judge_fuzz`, `judge_sim` and `judge_oracle` at the modules that already
judged (`fuzz_gate`, `sim_judge`, `oracle_judge`, which now also take a manifest), `judge_perf` at `perf_targets_judge`
and `judge_mutants` at `mutants_judge` (also `mutants-witness`), and adds `judge_witness_tests` (`witness_judge`).

The closure `verdict` (#371; main `verdict_module`, the target of `verdict.py`) is what the `rigor_verdict` action of
step 9 imports. It holds no module of the grade driver: no `grade_*.py` and no judge (`test_pydeps`, 15 files: `verdict`,
`verdict_inputs`, the leaf `tiers`, `baselines`, `approvals` and what they import). For that, the snapshot of a grade's
inputs left `verdict_inputs` for `input_snapshot` (driver side, with `grade_context` and `grade_tier`), and the facts only
the driver knows (the snapshot hashes, the gate checkout, the product, `--uncached`, the tier, the pinned toolchain
files) reach `verdict_inputs.build_inputs` as data (`input_snapshot.bound`), as design 2.6 puts them in `inputs.json`.
The tier names are in `tiers`; `grade_tier` says which tier a grading has.

A change to `layering_check.py` changes only `judge_layering`. A change to `findings.py` or `jsonio.py` changes almost
every judge, which is correct.

## The check: `tools/pydeps.py`

```sh
python3 -I tools/pydeps.py --check              # exit 1 and list every difference
python3 -I tools/pydeps.py --closures           # the rigor_py_closure targets
python3 -I tools/pydeps.py --closure NAME       # the files of that closure, as the rule lays them out
```

`--check` parses `gate/rigor_lib/BUCK` (literal calls only; any other statement is an error) and every module with
`ast`, and fails when:

- a module is the source of no `rigor_py`, or of more than one;
- a module imports a library module its target does not declare (`fails on an added undeclared import`), or a target
  declares a dep its sources do not import;
- a dep or a `main` names no `rigor_py` of the package;
- a module reads `__file__` and its target declares no resources, or a resource names a file that does not exist;
- the deps form a cycle (put the cycle in one target);
- a module in the closure of a `rigor_py_closure` imports through `importlib` or calls `__import__`.

It runs in `selftest/gate.sh` through `gate/tests/test_pydeps.py`, which also imports every closure in an isolated
interpreter from a directory holding only its files, with the rule's own import program, and shows that the closure of
`judge_layering` without `layering_os.py` fails with `ImportError`.

## The RE selftest: `selftest/rigor_py.sh`

It runs inside `selftest/product_checks.sh`, so the farm runs it whenever `tools/affected.toml` selects
`product_checks`: a change to `rules/`, `gate/rigor_lib/BUCK`, `gate/BUCK`, `tools/pydeps.py`, this selftest or most
library modules. The unit test above covers every change.

1. builds every closure of `gate//gate/rigor_lib` on RE;
2. `aquery`: the file list of each closure's action equals `tools/pydeps.py --closure`, the action is the
   `python3 -I -S -B` import, and only `judge_layering` holds `layering_check.py`;
3. in a scratch copy of the library (fresh nonce in `__init__.py`, so every import action runs on RE): after a change
   to `layering_check.py`, only `judge_layering`'s import action runs again, with a new action digest
   (`buck2 log what-ran`);
4. with `":layering_os"` removed from `layering_check`'s deps in the copy's BUCK, `judge_layering` fails on RE
   (`Remote command returned non-zero exit code`) with `ImportError: cannot import name 'layering_os'`.

## Adding a module

Add `rigor_py(name = "<module>", deps = [...])` to `gate/rigor_lib/BUCK` and run
`python3 -I tools/pydeps.py --check`; it names every dep that is missing or extra.

## Not covered

- The interpreter: the closure runs the worker image's `python3`. Since #363 the image is in the action key
  (`sb.worker_image`, [trust.md](trust.md), "Worker image"), not the interpreter on its own.
- `rigor grade` does not run the closures; judges still run in-process (steps 4 and 9).
- A module that opens a gate file by a path that is not derived from `__file__` (an argument, a constant) is not
  found by the check; such files are arguments or snapshot inputs of the grade.
