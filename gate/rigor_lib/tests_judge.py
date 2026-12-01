"""Judge of `tests-release` and `tests-san` (#359): one mode's results against the expected tests (tests_gate).

In role test-author (from the task contract) only presence is judged: the head is the stub commit, whose tests fail
by design (tests_gate `presence_only`)."""

from rigor_lib import approvals, contract, tests_gate
from rigor_lib.findings import GateResult
from rigor_lib.judge_io import OPTIONAL, REQUIRED

GATES = ("tests-release", "tests-san")
ROLES = {"task": REQUIRED, "results": REQUIRED, "expected": REQUIRED, "previous": OPTIONAL, "approvals": REQUIRED}


def presence_only(task):
    """Whether the task's role leaves the statuses unjudged (role test-author)."""
    return contract.load_contract(task).role == contract.ROLE_TEST_AUTHOR


def judge(manifest):
    only = presence_only(manifest.path("task"))
    expected = tests_gate.load_id_list(manifest.path("expected"))
    previous = manifest.optional("previous")
    previous = None if previous is None else tests_gate.load_id_list(previous)
    parsed = tests_gate.parse_results_directory(manifest.path("results"))
    result = tests_gate.judge(expected, previous, parsed, approvals.load_resolved(manifest.path("approvals")), only)
    return GateResult(manifest.gate, result.findings, result.metadata)
