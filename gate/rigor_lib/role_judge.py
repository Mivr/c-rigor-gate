"""The role test-author in the judges of part (b) of #359 (fuzz, sim, oracle, perf, mutants): the head is the stub
commit, so the gate is PASS with info `not-applicable` (P002 Q2). The role comes from the task contract, a role of
the manifest like any other input."""

from rigor_lib import contract
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding


def is_test_author(task):
    return contract.load_contract(task).role == contract.ROLE_TEST_AUTHOR


def not_applicable(manifest, empty):
    """The result of the gate in role test-author (`empty` is the rest of its metadata), else None."""
    role = contract.load_contract(manifest.path("task")).role
    if role != contract.ROLE_TEST_AUTHOR:
        return None
    return GateResult(manifest.gate, [finding("not-applicable", SEVERITY_INFO, role=role)], dict(empty, role=role))
