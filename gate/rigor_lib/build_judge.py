"""Judge of `build` (#359): the build status the planner recorded (grade_build.plan_tree) as findings.

The status is {"query": "ok" | "failed", "targets": [labels], "modes": {mode: {"exit_code": n, "outcomes": [[label,
outcome], ...]}}}, outcome `built`, `failed` (no SUCCESS in the build report) or `missing-output`. A mode whose build
exited non-zero with every target built is `build-failed` for `*`."""

import re

from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from rigor_lib.judge_io import REQUIRED

GATE_ID = "build"
GATES = (GATE_ID,)
ROLES = {"status": REQUIRED}
MODES = ("release", "san")
BUILT, FAILED, MISSING = "built", "failed", "missing-output"
_RULES = {FAILED: "build-failed", MISSING: "missing-output"}


def result_file_name(index, label):
    """The name the planner gives the results file of the `index`-th label of a mode (grade_build.collect_outcomes)."""
    return "%03d-%s.jsonl" % (index, re.sub(r"[^A-Za-z0-9_.-]", "_", label))


def mode_findings(mode, entry):
    """The findings of one mode's entry of the status."""
    found = []
    for label, outcome in entry["outcomes"]:
        if outcome not in (BUILT, FAILED, MISSING):
            raise InternalError("odd build outcome for %s: %r" % (label, outcome))
        if outcome != BUILT:
            found.append(finding(_RULES[outcome], mode=mode, target=label))
    if entry["exit_code"] != 0 and not found:
        found.append(finding("build-failed", mode=mode, target="*"))
    return found


def clean(mode, entry):
    """Whether the mode built every target and Buck2 exited 0: its results are what the tests gates judge."""
    return not mode_findings(mode, entry)


def judge_status(status, modes=MODES):
    """The GateResult of the build of `modes` (in this order) over a status document."""
    if status["query"] != "ok":
        return GateResult(GATE_ID, [finding("query-failed")], {})
    if not status["targets"]:
        return GateResult(GATE_ID, [finding("no-results-targets")], {})
    found, metadata = [], {"targets": status["targets"]}
    for mode in modes:
        entry = status["modes"][mode]
        found.extend(mode_findings(mode, entry))
        metadata[mode] = {"exit_code": entry["exit_code"]}
    return GateResult(GATE_ID, found, metadata)


def judge(manifest):
    return judge_status(manifest.data("status"))
