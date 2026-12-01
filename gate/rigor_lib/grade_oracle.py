"""The `oracle` step of `rigor grade` (T2G7, P330 §3.3; docs/oracle.md): the product's replayer runs every hidden Rust trace of the
`--oracle` bundle and `oracle_judge` compares the output with the trace.

The replayer is a plain `c_binary` of the product that the gate-owned `oracle-policy.toml` names (`replayer`): it reads one
`vm-trace/1` file on stdin and writes the replayed one on stdout (the `cfg` and `in` lines, and for each input the `fx` and `vw`
lines of the C app). The gate writes the package `gate-oracle/` into the scaffold cell of the grading tree (#362, `grade_packages`),
never into the product's directory: the bundle's traces (the excluded ones left out) and one `genrule` that runs the replayer
(named in the product's cell), built in the san platform, over each of them on a worker. The outputs are copied into `<work>/oracle/` and the package is removed again; the verdict holds
hashes and positions only, never trace text (`inputs.oracle_sha256`, the gate files' hashes, findings of oracle_judge). Besides the
judge's findings:

    oracle-replay-failed   the replayer did not build, or died or failed on a trace (the whole replay is one action)

A product without a policy and without `--oracle` passes with info `no-oracle`; with a bundle but no policy replayer it is exit 2.
In role test-author the head is the stub commit: PASS with info `not-applicable`. NOT_RUN unless the tree built and every test passed.
"""

import os
import shutil

from rigor_lib import cells, grade_build, grade_context, grade_fuzz, grade_judge, grade_packages, jsonio
from rigor_lib import oracle_bundle, oracle_judge, role_judge
from rigor_lib.errors import InternalError

GATE_ID = oracle_judge.GATE_ID
REQUIRED = grade_fuzz.REQUIRED
PLATFORM = "toolchains//:linux_san"
PACKAGE = "gate-oracle"
TARGET = "//%s:replay" % PACKAGE
RESULTS_DIR = "oracle"
POLICY_NAME, NORMALISE_NAME, EXCLUDED_NAME = "oracle-policy.toml", "oracle-normalise.toml", "oracle-excluded.toml"
_TAIL_CHARS = 4000
# The genrule is visible to the other generated packages of its grade: the graph engine builds it from `gate-evidence`
# in the san mode (#364); the in-process engine names it on the command line, where Buck2 checks no visibility.
LOAD_LINE = 'load("@gate//rules:grade_packages.bzl", "generated_visibility")\n'


def _sibling(g, name):
    path = os.path.join(os.path.dirname(g.args.product), name)
    return path if os.path.isfile(path) else None


def build_file_text(replayer, trace_ids):
    """The generated BUCK file: one genrule that replays every listed trace with the replayer (stdin to stdout), visible
    to the grade's other generated packages (`LOAD_LINE`).
    `replayer` is the replayer's real label (`<cell>//app:replay`, `replayer_label`): the package is not in its cell."""
    sources = ", ".join('"files/%s%s"' % (trace_id, oracle_bundle.SUFFIX) for trace_id in trace_ids)
    command = 'mkdir -p $OUT && for f in $SRCS; do $(location %s) < $f > $OUT/${f##*/} || exit 1; done' % replayer
    return (LOAD_LINE + '\nnative.genrule(\n    name = "replay",\n    srcs = [%s],\n    out = "traces",\n    cmd = %s,\n'
            '    visibility = generated_visibility(),\n)\n') % (
        sources, jsonio.canonical_dumps(command).decode("ascii"))


def replayer_label(replayer, tree):
    """The policy's replayer by its real label: a target of the product (`//app:replay`) as `<cell>//app:replay`, since
    the package is not in the product's cell; a label with a cell as it is."""
    text = cells.DISPLAY + replayer if replayer.startswith("//") else replayer
    return cells.buck_label(text, grade_context.tree_cell(tree))


def write_package(tree, replayer, path, bundle, due):
    """Write `gate-oracle/` (BUCK, the traces to replay) into the scaffold of `tree`; refuses what the product put in the way."""
    files = [(grade_packages.BUILD_FILE, build_file_text(replayer_label(replayer, tree), due).encode("utf-8"))]
    for trace_id in due:
        data = jsonio.read_bytes(os.path.join(path, oracle_bundle.FILES_DIR, trace_id + oracle_bundle.SUFFIX))
        if jsonio.sha256_hex(data) != bundle.file_sha256[trace_id]:
            raise InternalError("oracle bundle changed after it was snapshotted: %s" % trace_id)
        files.append(("files/%s%s" % (trace_id, oracle_bundle.SUFFIX), data))
    grade_packages.write(tree, PACKAGE, files)


def remove_package(tree):
    grade_packages.remove(tree, PACKAGE)


def _replay(g, replayer, path, bundle, due, directory):
    """Build the replay package, copy its outputs into `directory`. Returns (whether it replayed, driver metadata). In
    the graph engine (`g.graph`) the package was written before stage E2 and built there (graph_later)."""
    target = grade_packages.label(TARGET, g.tree)
    graph = getattr(g, "graph", None)
    if graph is None:
        write_package(g.tree, replayer, path, bundle, due)
        report = os.path.join(g.work, "build-report-oracle.json")
        if os.path.lexists(report):
            os.unlink(report)
        flags = ["--no-remote-cache"] if g.args.uncached else []
        code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", PLATFORM, "--build-report", report]
                                            + flags + [target])
        executed, cached = grade_build.action_counts(g.tree)
        entry = (grade_build.read_report(report, g.tree) or {}).get(target)
    else:
        results, code, _, executed, cached = graph.answer(GATE_ID)
        entry = results.get(target)
    metadata = {"executed_actions": executed, "cached_actions": cached, "exit_code": code}
    produced = _output_directory(g.tree, entry) if entry and entry.get("success") == "SUCCESS" else None
    if produced is None:
        # The replayer's own diagnostics are not kept: they may quote the trace it was given.
        return False, metadata
    os.makedirs(directory)
    for name in sorted(os.listdir(produced)):
        shutil.copyfile(os.path.join(produced, name), os.path.join(directory, name))
    return True, metadata


def _output_directory(tree, entry):
    outputs = entry.get("outputs", {}).get("DEFAULT", [])
    if len(outputs) != 1 or not isinstance(outputs[0], str):
        return None
    path = os.path.realpath(os.path.join(tree, outputs[0]))
    if not path.startswith(os.path.realpath(os.path.join(tree, "buck-out")) + os.sep):
        raise InternalError("oracle output outside buck-out: %s" % outputs[0])
    return path if os.path.isdir(path) else None


def _inputs(g, plan, results=None):
    """The judge's manifest roles (oracle_judge.ROLES)."""
    return {"task": g.args.task, "plan": None if plan is None else grade_judge.write_plan(g, GATE_ID, "plan", plan),
            "policy": _sibling(g, POLICY_NAME), "bundle": getattr(g.args, "oracle", None),
            "normalise": _sibling(g, NORMALISE_NAME), "excluded": _sibling(g, EXCLUDED_NAME), "results": results}


def preflight(g):
    """What the step reads and checks before it builds anything: (the traces to replay, None when there is nothing to
    judge but the policy's absence, the policy, the bundle's path, the bundle). Raises what the step raises."""
    policy = oracle_judge.load_policy(_sibling(g, POLICY_NAME))
    path = getattr(g.args, "oracle", None)
    bundle = oracle_bundle.load(path) if path is not None else None
    excluded = oracle_judge.load_excluded(_sibling(g, EXCLUDED_NAME))
    oracle_judge.load_table(_sibling(g, NORMALISE_NAME))   # a bad table is exit 2 before anything is built
    if bundle is None and not policy.required:
        return None, policy, path, bundle
    if bundle is not None:
        oracle_bundle.check(bundle, g.product.name)
        if oracle_bundle.digest(bundle) != g.inputs.get("oracle_sha256"):
            raise InternalError("oracle bundle differs from the one the verdict binds")
        if policy.replayer == "":
            raise InternalError("an oracle bundle needs `replayer` in %s" % POLICY_NAME)
    return [trace_id for trace_id in (bundle.ids if bundle else ()) if trace_id not in excluded.entries], policy, path, bundle


def _step(g):
    due, policy, path, bundle = preflight(g)
    if due is None:
        return grade_judge.run(g, oracle_judge, _inputs(g, None))
    replayed, driver, directory = True, {}, os.path.join(g.work, RESULTS_DIR)
    if due:
        try:
            replayed, driver = _replay(g, policy.replayer, path, bundle, due, directory)
        finally:
            remove_package(g.tree)
    if replayed:
        os.makedirs(directory, exist_ok=True)
    plan = {"replay": ("ok" if replayed else "failed") if due else "none"}
    return grade_judge.run(g, oracle_judge, _inputs(g, plan, directory if replayed else None), driver)


def oracle_gate_step(g):
    if any(g.status.get(gate) != "PASS" for gate in REQUIRED):
        return None  # no clean build and green tests: nothing to judge
    if role_judge.is_test_author(g.args.task):
        return grade_judge.run(g, oracle_judge, grade_judge.only(oracle_judge, task=g.args.task))
    return _step(g)
