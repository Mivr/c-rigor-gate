"""Judge of `tests-msan` and `tests-tsan` (T138, #359): one sanitizer mode's results with the `tests` rules
(tests_gate), over the subset of tests the mode has (grade_sanmodes has the rules).

The planner's `plan` file holds what it learned from Buck2: `attributes` ({results label: [test module, threads]}),
`blockers` ({module: the first sysroot library beyond pthread in its link closure, or null}; empty for tsan) and
`build` (null when the mode has no target; else {"exit_code", "startup": whether Buck2's stderr shows the sanitizer
runtime's start-up CHECK, "outcomes"} as build_judge reads them). `release` is the release results of the `build`
gate, which name the test ids of each target; `results` is this mode's."""

import os

from rigor_lib import approvals, build_judge, contract, jsonio, results_parse, tests_gate
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import REQUIRED

GATES = ("tests-msan", "tests-tsan")
ROLES = {"task": REQUIRED, "plan": REQUIRED, "release": REQUIRED, "results": REQUIRED, "expected": REQUIRED,
         "approvals": REQUIRED}
PREREQUISITE = "the RE worker must allow personality(ADDR_NO_RANDOMIZE) (docs/toolchain.md, The farm prerequisite)"


def release_ids(release_dir, labels):
    """{label: the test ids of its release results file}: the build gate named the files by the label's index."""
    ids = {}
    for index, label in enumerate(labels):
        name = build_judge.result_file_name(index, label)
        path = os.path.join(release_dir, name)
        if not os.path.isfile(path):
            raise InternalError("no release results for %s: %s" % (label, path))
        ids[label] = {record.test_id for record in results_parse.parse_file(name, jsonio.read_bytes(path)).records}
    return ids


def scope(mode, labels, attributes, blockers):
    """(labels the mode has a results target for, the info findings for the ones it has not)."""
    if mode == "tsan":
        return [label for label in labels if attributes[label][1]], []
    chosen, infos = [], []
    for label in labels:
        library = blockers.get(attributes[label][0])
        if library is None:
            chosen.append(label)
        else:
            infos.append(finding("msan-not-applicable", severity=SEVERITY_INFO, target=attributes[label][0],
                                 library=library))
    return chosen, infos


def expected_for(mode, expected, ids, labels, chosen):
    """The ids this mode must show: msan everything but the ids of the targets it lacks, tsan the ids of its targets."""
    if mode == "tsan":
        return expected & set().union(*(ids[label] for label in chosen)) if chosen else set()
    return expected - set().union(*(ids[label] for label in labels if label not in chosen))


def _built_findings(mode, build):
    if build["exit_code"] != 0 and build["startup"]:
        return [finding("sanitizer-startup", mode=mode, prerequisite=PREREQUISITE)]
    return build_judge.mode_findings(mode, build)


def judge(manifest):
    mode = manifest.gate[len("tests-"):]
    plan = manifest.data("plan")
    attributes = plan["attributes"]
    labels = sorted(attributes)
    ids = release_ids(manifest.path("release"), labels)
    chosen, infos = scope(mode, labels, attributes, plan["blockers"])
    metadata = {"mode": mode, "targets": chosen}
    if not chosen:
        rule = "no-threaded-tests" if mode == "tsan" else "no-msan-targets"
        return GateResult(manifest.gate, infos + [finding(rule, severity=SEVERITY_INFO)], metadata)
    wanted = expected_for(mode, tests_gate.load_id_list(manifest.path("expected")), ids, labels, chosen)
    build = plan["build"]
    found = _built_findings(mode, build)
    metadata["exit_code"] = build["exit_code"]
    if found:
        return GateResult(manifest.gate, infos + found, metadata)
    only = contract.load_contract(manifest.path("task")).role == contract.ROLE_TEST_AUTHOR
    parsed = tests_gate.parse_results_directory(manifest.path("results"))
    result = tests_gate.judge(wanted, None, parsed, approvals.load_resolved(manifest.path("approvals")), only)
    metadata.update(result.metadata)
    return GateResult(manifest.gate, infos + result.findings, metadata)
