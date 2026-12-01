"""Judge of `tests-stub` (P002 Q2, #359): in role test-author every new expected id fails on the stubs, in release and
in san (stub_judge). Any other role: PASS with info `not-applicable`, whatever the build did. Role test-author without
clean results of both modes (`release` or `san` null): NOT_RUN."""

import os

from rigor_lib import contract, stub_judge, tests_gate
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import OPTIONAL, REQUIRED

GATES = (stub_judge.GATE_ID,)
ROLES = {"task": REQUIRED, "release": OPTIONAL, "san": OPTIONAL, "expected": REQUIRED, "previous": REQUIRED}
NOT_APPLICABLE = "not-applicable"
PREVIOUS_NAME = "expected-tests.previous.json"


def judge(manifest):
    current = contract.load_contract(manifest.path("task")).role
    if current != contract.ROLE_TEST_AUTHOR:
        return GateResult(stub_judge.GATE_ID, [finding(NOT_APPLICABLE, severity=SEVERITY_INFO, role=current)],
                          {"role": current})
    if any(manifest.optional(mode) is None for mode in stub_judge.MODES):
        return None  # no clean results of both modes: nothing to judge
    previous = manifest.path("previous")
    if not os.path.isfile(previous):
        raise InternalError("role test-author needs %s next to product.toml" % PREVIOUS_NAME)
    parsed = {mode: stub_judge.parse_directory(manifest.path(mode)) for mode in stub_judge.MODES}
    expected = manifest.path("expected")
    if not os.path.isfile(expected):
        raise InternalError("missing %s" % expected)
    result = stub_judge.judge(tests_gate.load_id_list(expected), tests_gate.load_id_list(previous), parsed)
    return GateResult(stub_judge.GATE_ID, result.findings, dict(result.metadata, role=current))
