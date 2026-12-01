"""The `fuzz` step of `rigor grade` (T129, P003 §7.2, G23): every `c_fuzz` target of the product is built in the fuzz
platform, its outputs are collected into `<work>/fuzz/` in the layout `rigor fuzz` reads, and `fuzz_gate` judges them.

The run is a build action with declared outputs (`rules/fuzz.bzl`): a fixed seed and a number of runs, never a time, so
the action is deterministic and the action cache answers a repeat grade (`--uncached` applies as for every build).
What must be fuzzed comes from the applicability table of the grade (#34: every module the F-parser fact gives `fuzz`)
and the gate-owned policy, which can only add (`fuzz = true` or the `parser` profile in `policy.toml`,
`fuzz-regressions.json` beside it), see `fuzz_gate`. Without the table (the `applicability` step did not run) the step
is NOT_RUN. Findings of this step besides the judge's:

    fuzz-build-failed   a target did not build, or built without one of its five outputs (an error)

A product without a `c_fuzz` target and without a module that must be fuzzed passes with info `no-fuzz-targets`. In role
test-author the head is the stub commit: PASS with info `not-applicable`. NOT_RUN unless the tree built, the facts exist
and every test passed.
"""

import os
import re
import shutil

from rigor_lib import applicability, cells, fuzz_gate, grade_applicability, grade_build, grade_checks, grade_judge
from rigor_lib import grade_policy, jsonio, role_judge
from rigor_lib.errors import InternalError

GATE_ID = fuzz_gate.GATE_ID
REQUIRED = ("assemble", "buckfiles", "build", "tests-release", "tests-san")
PLATFORM = "toolchains//:linux_fuzz"
KIND = "fuzz_run"
REGRESSIONS_NAME = "fuzz-regressions.json"
RESULTS_DIR = "fuzz"
# sub-target of the run action -> suffix of its file in the results directory (`fuzz_gate._SUFFIXES`)
OUTPUTS = {"verdict": ".verdict", "report": ".report", "crash": ".crash", "stats": ".stats.json",
           "replayed": ".replayed"}
_TAIL_CHARS = 4000
_LABEL = re.compile(re.escape(cells.DISPLAY) + r"//[A-Za-z0-9_./+-]*:[A-Za-z0-9_./+-]+")


def fuzz_targets(tree, graph=None):
    """(code, labels of every c_fuzz run target of the product, sorted, stderr); in the graph engine from stage Q
    (`graph`, graph_later)."""
    code, out, err = grade_build.run_buck(tree, ["uquery", "kind(%s, //...)" % KIND]) if graph is None else graph.query(KIND)
    if code != 0:
        return code, [], err
    labels = sorted(line.strip() for line in out.splitlines() if line.strip())
    for label in labels:
        if not _LABEL.fullmatch(label):
            raise InternalError("odd target label from buck2: %r" % label)
    return 0, labels, err


def _built(results, label):
    entry = results.get(label)
    return entry is not None and entry.get("success") == "SUCCESS"


def build_targets(g, labels):
    """One build of every label; retried once when it died of a transport failure and left a target unbuilt (the same
    rule as the mutants build). Returns (results, exit code, stderr, executed, cached)."""
    report = os.path.join(g.work, "build-report-fuzz.json")
    flags = ["--no-remote-cache"] if g.args.uncached else []
    wanted = ["%s[%s]" % (label, name) for label in labels for name in OUTPUTS]   # the report lists them per target
    executed = cached = 0
    retried = False
    while True:
        if os.path.lexists(report):
            os.unlink(report)
        code, _, err = grade_build.run_buck(g.tree, ["build", "--target-platforms", PLATFORM, "--keep-going",
                                                     "--build-report", report] + flags + wanted)
        done_executed, done_cached = grade_build.action_counts(g.tree)
        executed, cached = executed + done_executed, cached + done_cached
        results = grade_build.read_report(report, g.tree) or {}
        missing = not all(_built(results, label) for label in labels)
        if retried or not (code != 0 and missing and grade_build.transport_failure(err)):
            return results, code, err, executed, cached
        retried = True


def _output_file(tree, entry, name):
    """The path of the output `name` of a built target (inside buck-out, a regular file), or None."""
    outputs = (entry.get("outputs") or {}).get(name)
    if not isinstance(outputs, list) or len(outputs) != 1 or not isinstance(outputs[0], str):
        return None
    path = os.path.realpath(os.path.join(tree, outputs[0]))
    if not path.startswith(os.path.realpath(os.path.join(tree, "buck-out")) + os.sep):
        raise InternalError("fuzz output outside buck-out: %s" % outputs[0])
    return path if os.path.isfile(path) else None


def collect(tree, labels, results, directory):
    """Copy the five outputs of every built target into `directory`, write `index.json`.
    Returns (the labels that did not build or lack an output, {facts label: id})."""
    os.makedirs(directory)
    failed, index = [], {}
    for number, label in enumerate(labels):
        entry = results.get(label)
        paths = {name: _output_file(tree, entry, name) for name in OUTPUTS} if _built(results, label) else {}
        if len(paths) != len(OUTPUTS) or None in paths.values():
            failed.append(label)
            continue
        ident = "t%03d" % number
        for name, suffix in OUTPUTS.items():
            shutil.copyfile(paths[name], os.path.join(directory, ident + suffix))
        index[facts_label(label)] = ident
    jsonio.write_atomic(os.path.join(directory, fuzz_gate.INDEX), jsonio.canonical_dumps(index))
    return failed, index


facts_label = fuzz_gate.facts_label


def regressions_path(g):
    path = os.path.join(os.path.dirname(g.args.product), REGRESSIONS_NAME)
    return path if os.path.isfile(path) else None


def _inputs(g, plan, facts=None, results=None):
    """The judge's manifest roles (fuzz_gate.ROLES)."""
    return {"task": g.args.task, "plan": None if plan is None else grade_judge.write_plan(g, GATE_ID, "plan", plan),
            "policy": grade_policy.policy_path(g), "applicability": grade_applicability.table_path(g),
            "facts": facts, "results": results, "regressions": regressions_path(g)}


def _step(g):
    table = grade_applicability.table_path(g)
    if table is None:
        return None   # no applicability table: what must be fuzzed is unknown
    graph = getattr(g, "graph", None)
    code, labels, err = fuzz_targets(g.tree, graph)
    if code != 0:
        return grade_judge.run(g, fuzz_gate, _inputs(g, {"query": "failed", "targets": [], "failed": [],
                                                          "product_cell": g.product_cell}),
                               {"stderr_tail": err[-_TAIL_CHARS:]})
    plan = {"query": "ok", "targets": labels, "failed": [], "product_cell": g.product_cell}
    required = fuzz_gate.load_policy(grade_policy.policy_path(g), applicability.load_table(table))
    if not labels and not required:
        return grade_judge.run(g, fuzz_gate, _inputs(g, plan))   # nothing to fuzz: no facts needed
    facts = grade_checks.build_facts(g)
    if isinstance(facts, str):
        return None  # the facts did not build: nothing to judge against
    directory = os.path.join(g.work, RESULTS_DIR)
    results, code, err, executed, cached = {}, 0, "", 0, 0
    if labels:
        results, code, err, executed, cached = build_targets(g, labels) if graph is None else graph.answer(GATE_ID)
    plan["failed"], _ = collect(g.tree, labels, results, directory)
    driver = {"executed_actions": executed, "cached_actions": cached, "exit_code": code}
    if code != 0:
        driver["stderr_tail"] = err[-_TAIL_CHARS:]
    return grade_judge.run(g, fuzz_gate, _inputs(g, plan, facts.directory, directory), driver)


def fuzz_gate_step(g):
    if any(g.status.get(gate) != "PASS" for gate in REQUIRED):
        return None  # no clean build and green tests: nothing to judge
    if role_judge.is_test_author(g.args.task):
        return grade_judge.run(g, fuzz_gate, grade_judge.only(fuzz_gate, task=g.args.task))
    return _step(g)
