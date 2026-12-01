"""The witness gates of `rigor grade` (P002, T039): `witness-tests` and `mutants-witness`.

The witness is the gate-held implementation the tests are judged against (docs/witness.md). Both gates
judge the modules W (`witness_scope.scope`, from the head's layout and the paths changed in `merge_base..head`):

* `witness-tests` assembles the witness tree (`<work>/tree-witness`: the head with the witness bundle's
  files in place of the impl paths of W), builds it in both modes and requires every expected test to pass
  there. Its own Buck2 daemon is shared with the next gate and stopped by `rigor grade`'s `finally` (#357).
  The head tree's daemon is stopped before (`_head_layout`), so the two never run at once.
* `mutants-witness` mutates the witness of the modules in W (the same generator, tests and rules as the
  head's `mutants`) and requires zero survivors. Approvals use their own kind.

Both are applicable only when W holds a module with a bundle entry; otherwise they pass with info
`witness-scope`, except in role test-author, where they are required: W = {} is `no-new-tests` and a module
of W without a bundle entry is `witness-missing` (an error in every role, #31), so such a grade never passes. A
witness byte-identical to the head is the head: its test results and mutants are reused (info `witness-equals-head`,
zero actions). One module whose witness files are byte-identical to the head's
impl files is not mutated again by `mutants-witness` when the head's `mutants` gate judged that module in this
grade (info `witness-module-equals-head`); in role test-author the head gate judges nothing, so nothing is
skipped there, and such a module's survivors may then be covered by the head's approval kind as well as the
witness's. No finding carries source text of the witness (Q1, point 4):
mutant findings lose `original`/`replacement`, and compiler output of a failed witness build stays out of
the metadata.
"""

import os
from dataclasses import dataclass

from rigor_lib import build_judge, contract, globs, grade_build, grade_context, grade_judge, grade_mutants, grade_policy
from rigor_lib import grade_steps, grade_tier, jsonio, mutants_judge, mutants_plan, verdict_inputs, witness_bundle
from rigor_lib import witness_judge, witness_scope
from rigor_lib import mutants_gate as rigor_mutants
from rigor_lib.errors import InternalError

TESTS_ID = "witness-tests"
MUTANTS_ID = "mutants-witness"
STATE_ATTR = "witness_state"   # set on the Grading by `witness-tests` for `mutants-witness`
MUTANT_RENAMES = mutants_judge.MUTANT_RENAMES
TEST_RENAMES = witness_judge.TEST_RENAMES
REDACTED_FIELDS = mutants_judge.REDACTED_FIELDS


@dataclass
class State:
    """What `witness-tests` hands to `mutants-witness`."""
    judged: list          # the modules of W that have a bundle entry (sorted)
    layout: object        # grade_mutants.Layout of the head
    listed: list          # the module labels of the policy
    run: object           # grade_build.TreeRun of the witness tree, or None when nothing was judged
    equals_head: bool     # the witness tree has exactly the head's product files
    same: tuple = ()      # the modules of `judged` whose witness files are exactly the head's impl files (sorted)


def _changed_paths(g):
    """Paths that differ between the merge base and the head (witness_judge.changed_paths of the git facts)."""
    return witness_judge.changed_paths(g.gitfacts)


def _head_layout(g):
    """The layout of the head tree, its last `buck2` command: the head's daemon is stopped here, so a grade never
    holds two daemons at once (#357); `witness-tests` and `mutants-witness` build in the witness tree. The graph engine
    (`g.graph`) answers it from stage Q and stops the head's daemon only if it builds the witness tree (graph_later)."""
    if getattr(g, "graph", None) is not None:
        return grade_mutants.read_graded_layout(g, grade_build.TreeRun(g.tree, g.work))
    try:
        layout = grade_mutants.read_graded_layout(g, grade_build.TreeRun(g.tree, g.work))
    finally:
        left = grade_context.kill_daemon(g.tree)
    grade_context.require_stopped(g.tree, left)   # never a head daemon beside the witness tree's
    return layout


def _head_manifest_sha(g):
    """The sha256 the `assemble` gate committed to for the head's product files."""
    path = os.path.join(g.results, "assemble.json")
    document = jsonio.strict_loads(jsonio.read_bytes(path))
    shas = [f["sha256"] for f in document["findings"] if f["rule"] == "product-manifest"]
    if len(shas) != 1:
        raise InternalError("assemble.json has no single product-manifest")
    return shas[0]


def _head_files(g):
    """{path: sha256} of the head's product files, as the `assemble` gate committed to them."""
    document = jsonio.strict_loads(jsonio.read_bytes(os.path.join(g.results, "assemble.json")))
    listed = document["metadata"]["manifest"]
    product = set(g.product_paths)
    return {path: sha for path, sha in listed if path in product}


def modules_equal_to_head(head_files, witness_files, impl_globs):
    """The modules of `impl_globs` ({label: impl globs}) that are the same code in both trees: the files under
    the module's impl paths are the same paths with the same sha256 in `head_files` and `witness_files`
    ({path: sha256} of each tree's product files). A file missing on either side, an extra one, or one differing
    byte makes the module different; so does a module with no file at all. Sorted."""
    compiled = witness_bundle.compile_impl_map(impl_globs)

    def own(files, label):
        return {path: sha for path, sha in files.items() if any(globs.matches(g, path) for g in compiled[label])}
    return tuple(label for label in sorted(compiled)
                 if own(head_files, label) and own(head_files, label) == own(witness_files, label))


def _expected_path(g):
    path = os.path.join(os.path.dirname(g.args.product), "expected-tests.json")
    if not os.path.isfile(path):
        raise InternalError("missing %s" % path)
    return path


def _without_compiler_output(metadata):
    """Build metadata without `stderr_tail`: diagnostics quote the lines of the witness."""
    clean = {}
    for key, value in metadata.items():
        if key == "stderr_tail":
            continue
        clean[key] = _without_compiler_output(value) if isinstance(value, dict) else value
    return clean


def _witness_snapshot(g):
    if g.witness is None:
        return None
    return os.path.join(g.work, verdict_inputs.INPUTS_DIR, verdict_inputs.WITNESS_NAME)


def _tests_inputs(g, plan, status=None, results=None):
    """The roles of witness_judge."""
    inputs = {"task": g.args.task, "policy": grade_policy.policy_path(g), "gitfacts": g.gitfacts,
              "witness": _witness_snapshot(g), "plan": grade_judge.write_plan(g, TESTS_ID, "plan", plan),
              "status": None if status is None else grade_judge.write_plan(g, TESTS_ID, "status", status),
              "expected": None, "approvals": None, "release": None, "san": None}
    if results is not None:
        inputs.update(expected=_expected_path(g), approvals=g.approvals_resolved,
                      release=results.get("release"), san=results.get("san"))
    return inputs


def witness_tests_gate(g):
    if g.status.get("assemble") != "PASS" or g.status.get("buckfiles") != "PASS":
        return None  # no trustworthy layout
    role = contract.load_contract(g.args.task).role
    path = grade_policy.policy_path(g)
    listed = grade_policy.load_modules(path)
    mapping = witness_scope.impl_map(grade_policy.load_document(path))
    layout = _head_layout(g)
    bundled = g.witness.modules if g.witness is not None else {}
    found, _, judged = witness_judge.scope_findings(role, _changed_paths(g), layout, mapping, listed, bundled)
    setattr(g, STATE_ATTR, State(judged, layout, listed, None, False))
    plan = {"layout": mutants_plan.layout_document(layout), "manifest_sha256": None, "equals_head": False}
    if not witness_judge.must_build(found, judged):
        return grade_judge.run(g, witness_judge, _tests_inputs(g, plan))  # nothing to build, or already failed
    if getattr(g, "graph", None) is not None:
        g.graph.building()
    return _build_and_judge(g, mapping, judged, plan)


def _build_and_judge(g, mapping, judged, plan):
    state = getattr(g, STATE_ATTR)
    tree = os.path.join(g.work, grade_context.WITNESS_TREE)
    _, manifest, _ = grade_steps.assemble_tree(g, tree, (g.witness, {label: mapping[label] for label in judged}))
    manifest_sha = jsonio.sha256_hex(jsonio.canonical_dumps(manifest))
    work = os.path.join(g.work, grade_context.WITNESS_WORK)
    os.makedirs(work)
    run = grade_build.TreeRun(tree, work, test_results=os.path.join(work, "test-results"),
                              mutants_reports=os.path.join(work, "mutants-reports"))
    state.run = run
    state.equals_head = manifest_sha == _head_manifest_sha(g) and set(g.built) == set(grade_context.MODES)
    state.same = modules_equal_to_head(_head_files(g), manifest, {label: mapping[label] for label in judged})
    plan.update(manifest_sha256=manifest_sha, equals_head=state.equals_head)
    if state.equals_head:
        # The witness is the head: its results are the head's (zero actions).
        return grade_judge.run(g, witness_judge, _tests_inputs(g, plan, results=g.built))
    graph = getattr(g, "graph", None)
    status, driver = grade_build.plan_tree(run, g.args.uncached) if graph is None else graph.witness_build(run, g.args.uncached)
    built = build_judge.judge_status(status)
    results = run.built if not built.findings else None
    driver = {"build": _without_compiler_output(driver), "executed_actions": driver.get("executed_actions", 0),
              "cached_actions": driver.get("cached_actions", 0)}
    return grade_judge.run(g, witness_judge, _tests_inputs(g, plan, status, results), driver)


redact_finding = mutants_judge.redact_finding
redact_summary = mutants_judge.redact_summary


def _head_result(g):
    """The head's `mutants` result, when that gate ran in this grade."""
    path = os.path.join(g.results, rigor_mutants.GATE_ID + ".json")
    if g.status.get(rigor_mutants.GATE_ID) is None or not os.path.isfile(path):
        return None
    return path


def mutants_witness_gate(g):
    state = getattr(g, STATE_ATTR, None)
    if g.status.get(TESTS_ID) != "PASS" or state is None:
        return None
    return _mutants(g, state)


def _plan_of(g, state):
    return {"judged": state.judged, "same": list(state.same), "equals_head": state.equals_head,
            "layout": mutants_plan.layout_document(state.layout), "tier": grade_tier.metadata(g)}


def witness_mutant_modules(g, state, head):
    """The modules `mutants-witness` mutates (`mutants_judge.witness_modules`), `head` the path of the head's `mutants`
    result or None."""
    document = jsonio.strict_loads(jsonio.read_bytes(head)) if head is not None else None
    return mutants_judge.witness_modules(_plan_of(g, state), state.listed, document)[2]


def _mutants(g, state):
    graph = getattr(g, "graph", None)
    # The graph engine gives the head's judgement without the driver's metadata, which this judge never reads.
    head = _head_result(g) if graph is None else graph.head_document()
    plan = _plan_of(g, state)
    modules = witness_mutant_modules(g, state, head)
    run = state.run or grade_build.TreeRun(g.tree, g.work, mutants_reports=os.path.join(
        g.work, grade_context.WITNESS_WORK, "mutants-reports"))   # nothing was judged: nothing is read there
    driver, built, found = {}, [], []
    if modules:
        if graph is not None:
            graph.witness_mutants(state.run, modules)
        driver["package_sha256"] = grade_mutants.write_package(state.run, modules, graph)
        found, build_metadata, built = grade_mutants.build_reports(state.run, g.args.uncached, modules, graph)
        driver.update(_without_compiler_output(build_metadata))
    plan.update(grade_mutants.plan_document(g, run, state.layout, modules, built, found))
    inputs = grade_mutants.judge_inputs(g, run, MUTANTS_ID, plan, head)
    return grade_judge.run(g, mutants_judge, inputs, driver, gate=MUTANTS_ID)
