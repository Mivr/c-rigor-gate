"""Judge of `witness-tests` (#359, P002, T039; docs/witness.md, docs/judges.md).

The modules W are judged from the head's layout (the planner's record of what Buck2 said, `mutants_plan`), the paths
changed in `merge_base..head` (the git facts), the policy's impl map and the witness bundle (`witness_scope`). The
planner (grade_witness) assembles and builds the witness tree only when W holds a module with a bundle entry and
nothing failed already; its plan is {"layout": ..., "manifest_sha256": the witness tree's product manifest, or null,
"equals_head": the witness tree is the head's} and `status` the witness tree's build status (build_judge). The tests
of each mode (`release`, `san`: the witness tree's results, or the head's when the witness is the head) are judged
against the expected tests with the witness rule names. No finding carries source text of the witness (Q1, point 4),
and compiler output of a failed witness build stays out of the result.

Roles: `task`, `policy`, `gitfacts`, `witness` (the snapshot of the bundle, or null), `plan`, `status`, `expected`,
`approvals`, `release`, `san`.
"""

from dataclasses import dataclass

from rigor_lib import build_judge, contract, gitfacts_data, grade_policy, mutants_plan, tests_gate, witness_bundle
from rigor_lib import witness_scope
from rigor_lib.findings import SEVERITY_ERROR, SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import OPTIONAL, REQUIRED

TESTS_ID = "witness-tests"
GATES = (TESTS_ID,)
ROLES = {"task": REQUIRED, "policy": REQUIRED, "gitfacts": REQUIRED, "witness": OPTIONAL, "plan": REQUIRED,
         "status": OPTIONAL, "expected": OPTIONAL, "approvals": OPTIONAL, "release": OPTIONAL, "san": OPTIONAL}
MODES = ("release", "san")
TEST_RENAMES = {"test-not-pass": "witness-test-not-pass"}


def changed_paths(gitfacts):
    """Paths that differ between the merge base and the head, as `git diff --name-only` lists them (the git facts)."""
    found = []
    for entry in gitfacts_data.load(gitfacts).changed:
        try:
            found.append(entry.path.decode("utf-8"))
        except UnicodeDecodeError:
            continue  # never copied into a tree; the contract gate reports it
    return sorted(set(found))


def scope_findings(role, changed, layout, mapping, listed, bundled):
    """(findings, metadata, judged) of W: the modules in scope, those of them with a bundle entry (`judged`), and the
    findings that make a grade fail before anything is built (`no-new-tests`, `witness-missing`, missing impl globs)."""
    mutated = mutants_plan.mutated(layout, listed)
    found = witness_scope.impl_missing(mapping, mutated)
    scope = witness_scope.scope(role, changed, layout, mapping, mutated)
    judged = [label for label in scope if label in bundled]
    found.append(finding("witness-scope", severity=SEVERITY_INFO, role=role, modules=scope, judged=judged))
    if role == contract.ROLE_TEST_AUTHOR and not scope:
        # A test-author grade must judge its tests against a witness: nothing in scope is never a PASS.
        found.append(finding("no-new-tests", role=role, modules=scope))
    found.extend(finding("witness-missing", module=label) for label in scope if label not in bundled)
    return found, {"role": role, "scope": scope, "judged": judged}, judged


def must_build(found, judged):
    """Whether the witness tree is assembled and built: W has a judged module and nothing failed already."""
    return bool(judged) and not any(item["severity"] == SEVERITY_ERROR for item in found)


@dataclass(frozen=True)
class _Results:
    results: str
    expected: str
    previous: object
    resolved_approvals: str


def _tests(manifest):
    """`rigor tests` over the results of each mode, with the witness rule names and the mode added."""
    found = []
    for mode in MODES:
        result = tests_gate.run(_Results(manifest.path(mode), manifest.path("expected"), None,
                                         manifest.path("approvals")))
        found.extend(dict(item, rule=TEST_RENAMES.get(item["rule"], item["rule"]), mode=mode)
                     for item in result.findings)
    return found


def build_findings(result):
    """Findings of the witness build, as `witness-build-failed` (the original rule is `kind`)."""
    return [finding("witness-build-failed", **{k: v for k, v in item.items() if k not in ("rule", "severity")},
                    kind=item["rule"]) for item in result.findings]


def judge(manifest):
    role = contract.load_contract(manifest.path("task")).role
    policy = manifest.path("policy")
    witness = manifest.optional("witness")
    plan = manifest.data("plan")
    found, metadata, judged = scope_findings(
        role, changed_paths(manifest.path("gitfacts")), mutants_plan.layout_of(plan["layout"]),
        mapping=witness_scope.impl_map(grade_policy.load_document(policy)), listed=grade_policy.load_modules(policy),
        bundled=witness_bundle.load(witness).modules if witness is not None else {})
    if not must_build(found, judged):
        return GateResult(TESTS_ID, found, metadata)  # nothing to build, or already failed
    found.append(finding("witness-manifest", severity=SEVERITY_INFO, sha256=plan["manifest_sha256"]))
    metadata["manifest_sha256"] = plan["manifest_sha256"]
    if plan["equals_head"]:
        # The witness is the head: its results are the head's (zero actions).
        found.append(finding("witness-equals-head", severity=SEVERITY_INFO))
        found.extend(_tests(manifest))
        metadata.update(executed_actions=0, cached_actions=0, equals_head=True)
        return GateResult(TESTS_ID, found, metadata)
    built = build_judge.judge_status(manifest.data("status"))
    metadata["build"] = built.metadata
    metadata["equals_head"] = False
    found.extend(build_findings(built))
    if not built.findings:
        found.extend(_tests(manifest))
    return GateResult(TESTS_ID, found, metadata)
