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

from rigor_lib import applicability, applicability_judge, facts_third_party, grade_checks, grade_judge, grade_policy, jsonio
from rigor_lib import judge_io

GATE_ID = applicability.GATE_ID
STRUCTURE_GATE = "structure"
STRUCTURE_DIR = "structure-facts"   # grade_structure writes it (fresh_dir)


def table_path(g):
    """The table this grading wrote, or None when the step did not run."""
    return getattr(g, "applicability", None)


def applicability_gate(g):
    """The planner of `applicability` (applicability_judge); it writes the judge's table where `fuzz`, `sim` and
    `mutants` read it and records its path on the grading."""
    if g.status.get(STRUCTURE_GATE) not in ("PASS", "FAIL"):
        return None   # the tree did not compile: no structure facts, nothing to decide
    built = grade_checks.build_facts(g)
    if isinstance(built, str):
        return None
    sourced = getattr(g, "structure_modules", None)   # None: every module with compiled units (fail closed)
    plan = grade_judge.write_plan(g, GATE_ID, "plan", {"sourced": None if sourced is None else sorted(sourced)})
    result, outputs = grade_judge.judgement(g, applicability_judge, {
        "facts": built.directory, "structure": os.path.join(g.work, STRUCTURE_DIR), "policy": grade_policy.policy_path(g),
        "third_party": facts_third_party.DEFAULT_DIR, "plan": plan})
    path = os.path.join(g.work, applicability.TABLE_NAME)
    jsonio.write_atomic(path, outputs["table"])
    g.applicability = path
    return judge_io.merged(result, {"table": path})
