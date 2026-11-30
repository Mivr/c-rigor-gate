"""The `applicability` step of `rigor grade` (#34): where each check applies, decided from computed facts.

It reads what earlier steps already made and builds nothing: the release facts of the fact gates (grade_checks), the
structure facts of `structure` (`<work>/structure-facts`), the gate-owned policy and the third-party lists. It writes
the table to `<work>/applicability.json` (`applicability.build`) and records its path on the grading, for `fuzz` and
`sim` (no tier reads it since #31: no mutation is deferred). Its findings: every row (info `applies`), the table's sha256 (info
`applicability-table`), and the errors `structure-missing`, `profile-unknown`, `profile-below-floor` and
`level-key-obsolete` (a module table that still carries the `level` key, #31).

NOT_RUN unless `structure` produced a result (the tree compiled) and the facts were built: without them nothing can be
decided, and the gates that read the table are NOT_RUN as well (fail closed).
"""

import os

from rigor_lib import applicability, facts_data, facts_third_party, grade_checks, grade_policy, jsonio, structure_data
from rigor_lib.findings import GateResult

GATE_ID = applicability.GATE_ID
STRUCTURE_GATE = "structure"
STRUCTURE_DIR = "structure-facts"   # grade_structure writes it (fresh_dir)


def table_path(g):
    """The table this grading wrote, or None when the step did not run."""
    return getattr(g, "applicability", None)


def load_structures(directory):
    """{label: Structure}; {} when `structure` had no module with sources (it then writes no directory) or none built."""
    if not os.path.isdir(directory) or not os.listdir(directory):
        return {}
    return structure_data.load_structure_dir(directory)


def applicability_gate(g):
    if g.status.get(STRUCTURE_GATE) not in ("PASS", "FAIL"):
        return None   # the tree did not compile: no structure facts, nothing to decide
    built = grade_checks.build_facts(g)
    if isinstance(built, str):
        return None
    facts_by_label = facts_data.load_facts_dir(built.directory)
    structures = load_structures(os.path.join(g.work, STRUCTURE_DIR))
    document = grade_policy.load_document(grade_policy.policy_path(g))
    sourced = getattr(g, "structure_modules", None)   # None: every module with compiled units (fail closed)
    table, found = applicability.build(document, facts_by_label, structures, facts_third_party.load(), sourced)
    path = os.path.join(g.work, applicability.TABLE_NAME)
    jsonio.write_atomic(path, applicability.table_bytes(table))
    g.applicability = path
    found.extend(applicability.info_findings(table))
    return GateResult(GATE_ID, found, {"modules": len(table["modules"]), "table": path})
