"""Judge of `structure` (T032, #31, #359): the structure facts of every module that built, held to the one table of
structure_limits.py by `rigor structure` with a policy the judge writes in memory; the modules the policy lists that
have no facts; the real text of the headers of header-only modules (`refused-source`, #331).

The planner's `plan` file: `every` (every module label with facts, header-only ones included), `header_only`
([{"label", "headers": [[header as declared, its tree-relative path]]}]), `modules` (the modules with sources, in the order their
structure facts are numbered) and `built` (those whose `c_structure` target built). `structure` is the directory of
their structure facts (null when no module has sources), `tree` the grading tree the headers are read from."""

import os

from rigor_lib import cscan, grade_policy, jsonio, structure, structure_data
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding
from rigor_lib.judge_io import OPTIONAL, REQUIRED

GATES = (structure.GATE_ID,)
ROLES = {"policy": REQUIRED, "plan": REQUIRED, "tree": REQUIRED, "structure": OPTIONAL}
GENERATED_POLICY = "<structure policy>"


def source_findings(label, name, data):
    """`refused-source` for each refusal of the rules over real product text (`cscan.source_refusals`, #331) in one file."""
    try:
        refusals = cscan.source_refusals(data.decode("utf-8", "replace"))
    except cscan.LexError as error:
        return [finding("refused-source", module=label, file=name, check="lex", reason=str(error))]
    return [finding("refused-source", module=label, file=name, line=line, check=rule, reason=why)
            for line, rule, why in refusals]


def header_only_findings(tree, header_only):
    """#331: a header-only module has no compile and no `c_structure` target, and a header that only another build mode
    includes is read by no compile the structure scanner runs. So each header such a module declares is read from the
    grading tree, as the scanner reads every file a module with sources declares (`structure_scan.check_declared`)."""
    root = os.path.realpath(tree)
    found = []
    for module in header_only:
        for name, relative in module["headers"]:
            path = os.path.realpath(os.path.join(tree, relative))
            if not path.startswith(root + os.sep):
                raise InternalError("%s: a header outside the tree: %r" % (module["label"], name))
            found.extend(source_findings(module["label"], relative, jsonio.read_bytes(path)))
    return found


def policy_text(labels, allow_unions=()):
    """The `rigor structure` policy for the modules that built. The product's `[global] allow_unions` (T041) is
    carried over for the modules that built."""
    out = []
    listed = sorted(set(allow_unions) & set(labels))
    if listed:
        out.append("[global]\nallow_unions = %s\n" % jsonio.canonical_dumps(listed).decode("utf-8").strip())
    for label in labels:
        out.append('[module.%s]\n' % jsonio.canonical_dumps(label).decode("utf-8").strip())
    return "\n".join(out)


def judge(manifest):
    plan, policy = manifest.data("plan"), manifest.path("policy")
    listed = grade_policy.load_modules(policy)
    allow_unions = grade_policy.load_allow_unions(policy)
    found = [finding("policy-module-without-facts", module=label) for label in sorted(set(listed) - set(plan["every"]))]
    found.extend(header_only_findings(manifest.path("tree"), plan["header_only"]))
    if not plan["modules"]:
        found.append(finding("no-structure-modules"))
        return GateResult(structure.GATE_ID, found, {"modules": {}})
    built = [label for label in plan["modules"] if label in set(plan["built"])]
    found.extend(finding("structure-build-failed", module=label) for label in plan["modules"] if label not in built)
    metadata = {"modules": {}}
    if built:
        text = policy_text(built, allow_unions).encode("utf-8")
        modules, trusted, cast_module, unions = structure.parse_policy(text, GENERATED_POLICY)
        structures = structure_data.load_structure_dir(manifest.path("structure"))
        result = structure.decide(structures, modules, trusted, cast_module, unions)
        found.extend(result.findings)
        metadata.update({k: v for k, v in result.metadata.items() if k != "modules"})
        metadata["modules"] = result.metadata["modules"]
    return GateResult(structure.GATE_ID, found, metadata)
