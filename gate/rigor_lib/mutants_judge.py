"""Judges of `mutants` and `mutants-witness` (#359, docs/judges.md, docs/witness.md).

The planners (grade_mutants, grade_witness) read the layout of the tree from Buck2, write the `c_mutants` package,
build it in chunks and copy the reports; their plan is {"layout": mutants_plan.layout_document, "tier": the tier's
metadata, "product_cell": the cell the modules were built in, "modules": the labels built, in order, "chunks": the
indexes of each build, in build order, "built": the indexes whose report built, "perf_failed": the indexes whose perf
evidence did not}. The judge decides again from the
layout and the policy which modules are mutated (`mutants_plan.plan`) and judges the reports with `rigor mutants`'
own code (`mutants_gate.judge_reports`), with a policy it writes in memory.

`mutants-witness` also has, in its plan, what `witness-tests` found ("judged": the modules of W with a bundle entry,
"same": those whose witness files are the head's impl files, "equals_head": the witness tree is the head tree), and
`head`: the head's own `mutants` result, when that gate ran. No finding or summary carries the text of a mutation of
the witness (Q1, point 4).

Roles: `task`, `policy` (products/<p>/policy.toml), `perf` (the snapshot of the perf bundle, or null), `plan`,
`reports`, `perf_results`, `approvals` (the grade's resolved approvals), `head`.
"""

from rigor_lib import approvals, grade_policy, jsonio, mutants_gate, mutants_perf, mutants_plan, mutants_report
from rigor_lib import perf_policy, perf_targets_judge, role_judge
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import OPTIONAL, REQUIRED

GATE_ID = mutants_gate.GATE_ID
WITNESS_ID = "mutants-witness"
GATES = (GATE_ID, WITNESS_ID)
ROLES = {"task": REQUIRED, "policy": REQUIRED, "perf": OPTIONAL, "plan": OPTIONAL, "reports": OPTIONAL,
         "perf_results": OPTIONAL, "approvals": OPTIONAL, "head": OPTIONAL}
MUTANT_RENAMES = {"survived-mutant": "witness-survived-mutant"}
REDACTED_FIELDS = ("original", "replacement")


def build_findings(modules, plan):
    """`mutants-build-failed` for a module whose report did not build, `perf-build-failed` for one whose perf
    evidence did not; chunk by chunk, in the order the planner built them (`chunks`: the indexes of each build)."""
    chunks = plan["chunks"]
    if sorted(i for chunk in chunks for i in chunk) != list(range(len(modules))):
        raise InternalError("mutants: the chunks %s are not the %d modules built" % (chunks, len(modules)))
    built, perf_failed = set(plan["built"]), set(plan["perf_failed"])
    found = []
    for chunk in chunks:
        found.extend(finding("mutants-build-failed", module=modules[i].label) for i in chunk if i not in built)
        found.extend(finding("perf-build-failed", module=modules[i].label) for i in chunk if i in perf_failed)
    return found


def _relabel(found, names):
    return [dict(item, module=names.get(item["module"], item["module"])) if "module" in item else item
            for item in found]


def judge_modules(manifest, plan, modules, approval_kind=approvals.KIND_EQUIVALENT_MUTANT, renames=None,
                  extra_kinds=None):
    """`rigor mutants` over the reports of the modules that built, with the policy the gate writes for them.

    Returns (findings, per-module summaries, approvals used, {kind: approvals used}), in the product's labels.
    `approval_kind` covers a survivor; `renames` maps a finding rule to the rule it is reported as. `extra_kinds` maps
    a module (product label) to further approval kinds accepted for it alone."""
    built = plan["built"]
    listed, classes = mutants_gate.policy_of_text(mutants_plan.policy_text([modules[i] for i in built]))
    reports = mutants_report.load_reports_dir(manifest.path("reports"))
    approval_set = approvals.load_resolved(manifest.path("approvals"))
    evidence = mutants_perf.load_dir(manifest.optional("perf_results"))
    extra = {mutants_plan.target_label(modules[i]): kinds for i in built
             for kinds in [(extra_kinds or {}).get(modules[i].label)] if kinds}
    result = mutants_gate.judge_reports(reports, listed, classes, approval_set, evidence, plan["product_cell"],
                                        approval_kind, extra)
    names = {mutants_plan.target_label(modules[i]): modules[i].label for i in built}
    summaries = {names.get(label, label): summary for label, summary in result.metadata["modules"].items()}
    found = _relabel(result.findings, names)
    if renames:
        found = [dict(item, rule=renames.get(item["rule"], item["rule"])) for item in found]
    return found, summaries, result.metadata["approvals_used"], result.metadata["approvals_used_by_kind"]


def _check_modules(plan, modules):
    if plan["modules"] != [m.label for m in modules]:
        raise InternalError("mutants: the planner built %s, the judge mutates %s" % (plan["modules"],
                                                                                    [m.label for m in modules]))


def head_plan(manifest, plan):
    """mutants_plan.Plan of the head: every module of the policy, with its perf targets."""
    targets = perf_targets_judge.targets_of(manifest.path("policy"), manifest.optional("perf"))
    return mutants_plan.plan(mutants_plan.layout_of(plan["layout"]), grade_policy.load_modules(manifest.path("policy")),
                             perf_policy.by_module(targets))


def _head(manifest):
    answer = role_judge.not_applicable(manifest, {"modules": {}})
    if answer is not None:
        # The head is the stub commit: its mutants could only be `baseline-red`. The witness is mutated
        # instead (`mutants-witness`), and modules outside W kept their code and tests (P002 Q2).
        return answer
    plan = manifest.data("plan")
    chosen = head_plan(manifest, plan)
    found, modules = list(chosen.findings), chosen.modules
    if not modules:
        return GateResult(GATE_ID, found, dict(plan["tier"], modules={}))
    _check_modules(plan, modules)
    found.extend(build_findings(modules, plan))
    metadata = dict(plan["tier"], targets={m.label: mutants_plan.target_label(m) for m in modules}, modules={},
                    approvals_used=[])
    if plan["built"]:
        # The policy names only the modules that built: a missing one already has its own finding.
        judged, metadata["modules"], metadata["approvals_used"], _ = judge_modules(manifest, plan, modules)
        found.extend(judged)
    return GateResult(GATE_ID, found, metadata)


def redact_finding(item):
    """A mutant finding without the text of the mutation (Q1, point 4)."""
    return {key: value for key, value in item.items() if key not in REDACTED_FIELDS}


def redact_summary(summary):
    """A per-module mutants summary without the replacement text of its survivors."""
    survivors = [{k: v for k, v in item.items() if k != "replacement"} for item in summary["survivors"]]
    return dict(summary, survivors=survivors)


def renamed(item):
    return redact_finding(dict(item, rule=MUTANT_RENAMES.get(item["rule"], item["rule"])))


def head_mutants(head, labels):
    """(findings, summaries) of the head's `mutants` result (`head`: its document, or None) for `labels`, or None when
    it cannot stand in: it did not run to a judgement, did not cover every label, or used an approval (whose kind is
    the implementer's, not the witness's)."""
    if head is None:
        return None
    metadata = head["metadata"]
    summaries = metadata.get("modules")
    if not isinstance(summaries, dict) or metadata.get("approvals_used") != [] or not set(labels) <= set(summaries):
        return None
    found = [renamed(item) for item in head["findings"] if item.get("module") in labels]
    return found, {label: redact_summary(summaries[label]) for label in labels}


def judged_by_head(head, labels):
    """Those of `labels` that the head's `mutants` gate judged in this grade: its result has a summary for the module.
    In role test-author it is not applicable and has none, and a module whose head mutants did not build has none
    either: such a module is never skipped."""
    summaries = head["metadata"].get("modules") if head is not None else None
    if not isinstance(summaries, dict):
        return []
    return [label for label in labels if label in summaries]


def witness_modules(plan, listed, head):
    """What `mutants-witness` decides before anything is built, from the plan of `witness-tests` and the head's result.
    Returns (findings, metadata, the modules to mutate, reused head result or None)."""
    judged = plan["judged"]
    found = [finding("witness-scope", severity=SEVERITY_INFO, modules=judged)]
    if not judged:
        return found, {"modules": {}, "approvals_used": []}, [], None
    chosen = mutants_plan.plan(mutants_plan.layout_of(plan["layout"]), listed)
    modules = [m for m in chosen.modules if m.label in judged]
    found.extend(renamed(item) for item in chosen.findings if item.get("module") in judged)
    metadata = dict(plan["tier"], scope=judged, modules={}, approvals_used=[])
    if not modules:
        return found, metadata, [], None
    reused = head_mutants(head, [m.label for m in modules]) if plan["equals_head"] else None
    if reused is not None:
        found.append(finding("witness-equals-head", severity=SEVERITY_INFO))
        found.extend(reused[0])
        metadata.update(modules=reused[1], executed_actions=0, cached_actions=0, equals_head=True)
        return found, metadata, [], reused
    metadata["equals_head"] = False
    # A module whose witness is byte for byte the head's code was judged by the head's `mutants` gate in this
    # grade, against the same tests: it is not mutated a second time (and needs no second, witness-kind approval).
    skipped = judged_by_head(head, [m.label for m in modules if m.label in plan["same"]])
    found.extend(finding("witness-module-equals-head", severity=SEVERITY_INFO, module=label, judged_by=GATE_ID)
                 for label in skipped)
    metadata["equal_to_head"] = skipped
    return found, metadata, [m for m in modules if m.label not in skipped], None


def _witness(manifest):
    plan = manifest.data("plan")
    head = manifest.optional("head")
    head = jsonio.strict_loads(jsonio.read_bytes(head)) if head is not None else None
    found, metadata, modules, reused = witness_modules(plan, grade_policy.load_modules(manifest.path("policy")), head)
    if not modules:
        return GateResult(WITNESS_ID, found, metadata)
    _check_modules(plan, modules)
    found.extend(build_findings(modules, plan))
    metadata["targets"] = {m.label: mutants_plan.target_label(m) for m in modules}
    # A module that is the head's code but was not skipped (role test-author, where the head gate judges nothing)
    # is mutated and judged here like any other, and its survivors may also be covered by the head's approval
    # kind: a mutant id is bound to the function's body (mutate/gen.py), so an `equivalent-mutant` approval that
    # matches is the approval of this very mutant of this very code. A survivor that weakened tests let through has
    # no approval of either kind. Every other module: the witness kind alone.
    head_kind = [m.label for m in modules if m.label in plan["same"]]
    metadata["head_approvals_accepted"] = head_kind
    metadata["approvals_used_by_kind"] = {}
    if plan["built"]:
        judged, summaries, used, by_kind = judge_modules(
            manifest, plan, modules, approvals.KIND_WITNESS_EQUIVALENT_MUTANT, MUTANT_RENAMES,
            {label: (approvals.KIND_EQUIVALENT_MUTANT,) for label in head_kind})
        found.extend(redact_finding(item) for item in judged)
        metadata["modules"] = {label: redact_summary(s) for label, s in summaries.items()}
        metadata["approvals_used"], metadata["approvals_used_by_kind"] = used, by_kind
    return GateResult(WITNESS_ID, found, metadata)


def judge(manifest):
    return _head(manifest) if manifest.gate == GATE_ID else _witness(manifest)
