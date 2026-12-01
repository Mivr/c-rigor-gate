"""Judge of `applicability` (#34, #359): where each check applies, decided from computed facts (applicability.build).

It reads the release facts, the structure facts (`structure`: a directory that may be missing or empty when no module
has sources or none built), the gate-owned policy and the third-party lists, and the planner's `plan`:
{"sourced": the modules with product sources whose structure facts `structure` expected, or null for every module with
compiled units}. Besides the result it makes the table (output `table`) that `fuzz`, `sim` and `mutants` read."""

import os

from rigor_lib import applicability, facts_data, facts_third_party, grade_policy, structure_data
from rigor_lib.findings import GateResult
from rigor_lib.judge_io import REQUIRED

GATES = (applicability.GATE_ID,)
ROLES = {"facts": REQUIRED, "structure": REQUIRED, "policy": REQUIRED, "third_party": REQUIRED, "plan": REQUIRED}
OUTPUTS = ("table",)


def load_structures(directory):
    """{label: Structure}; {} when `structure` had no module with sources (it then writes no directory) or none built."""
    if not os.path.isdir(directory) or not os.listdir(directory):
        return {}
    return structure_data.load_structure_dir(directory)


def judge(manifest):
    facts_by_label = facts_data.load_facts_dir(manifest.path("facts"))
    structures = load_structures(manifest.path("structure"))
    document = grade_policy.load_document(manifest.path("policy"))
    third = facts_third_party.load(manifest.path("third_party"))
    sourced = manifest.data("plan")["sourced"]
    table, found = applicability.build(document, facts_by_label, structures, third,
                                       None if sourced is None else frozenset(sourced))
    found.extend(applicability.info_findings(table))
    result = GateResult(applicability.GATE_ID, found, {"modules": len(table["modules"])})
    return result, {"table": applicability.table_bytes(table)}
