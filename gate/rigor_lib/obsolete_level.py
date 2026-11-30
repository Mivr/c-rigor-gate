"""The `level` key a module table of the policy may no longer carry (#31). Pure.

There are no rigor levels: every check applies wherever the facts say it can (docs/profiles.md), so no gate reads
the key and a policy that still carries it is refused. Two gates say so, each from its own side, so a stale policy can
never grade PASS: `symbols`, which owns the policy schema (`policy-level-key`), and `applicability`, which decides where
checks apply (`level-key-obsolete`). This module is the only place in the gate that names the key.
"""

from rigor_lib.findings import finding

KEY = "level"
SCHEMA_RULE = "policy-level-key"
OBSOLETE_RULE = "level-key-obsolete"


def carriers(tables):
    """[(label, value)] of the module tables ({label: table}) that carry the key, by label."""
    return [(label, tables[label][KEY]) for label in sorted(tables) if isinstance(tables[label], dict)
            and KEY in tables[label]]


def findings(rule, carried):
    """One error finding RULE per (label, value) of `carriers`, with the value the table still declares."""
    return [finding(rule, module=label, value=repr(value)) for label, value in carried]
