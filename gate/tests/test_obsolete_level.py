"""#31: there are no rigor levels. No module of the gate names L1..L5 or reads a `level`; only `obsolete_level`
names the key, so the gate can report a policy that still carries it."""

import re
import unittest

from rigor_lib import (grade_policy, grade_structure, grade_tier, lane_mutants, mutants_gate, obsolete_level, policy_check,
                       profiles, structure_limits)
from tests.helpers import GATE_DIR

REPO = GATE_DIR.parent
SOURCES = ("gate/rigor_lib/*.py", "gate/tools/*", "mutate/*.py", "third_party/*.py", "tools/*.py", "tools/mutants",
           "rules/*")
LEVEL_NAMES = re.compile(r"\bL[1-5]\b|\bSTRICT_LEVELS\b|\bBY_LEVEL\b|load_levels|level_floor|structure_level"
                         r"|\.level\b|--level\b")
KEY_LITERAL = re.compile(r"""["']level["']""")
KEY_OWNER = "gate/rigor_lib/obsolete_level.py"


def hits(pattern, exempt=()):
    found = []
    for glob in SOURCES:
        for path in sorted(p for p in REPO.glob(glob) if p.is_file()):
            relative = str(path.relative_to(REPO))
            if relative in exempt:
                continue
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                if pattern.search(line):
                    found.append("%s:%d: %s" % (relative, number, line.strip()))
    return found


class OneRule(unittest.TestCase):
    def test_no_source_names_a_level(self):
        self.assertEqual(hits(LEVEL_NAMES), [])

    def test_only_obsolete_level_spells_the_key(self):
        self.assertEqual(hits(KEY_LITERAL, exempt=(KEY_OWNER,)), [])
        self.assertEqual(obsolete_level.KEY, "level")

    def test_the_level_tables_and_readers_are_gone(self):
        for module, names in ((structure_limits, ("L1", "L2", "L3", "BY_LEVEL", "for_level")),
                              (grade_policy, ("LEVELS", "load_levels")),
                              (mutants_gate, ("LEVELS", "STRICT_LEVELS")),
                              (profiles, ("LEVELS", "EXEMPT_EDGE_KINDS")),
                              (grade_structure, ("structure_level", "MAX_STRUCTURE_LEVEL")),
                              (grade_tier, ("deferred", "DEFERRED_LEVELS")),
                              (lane_mutants, ("LEVELS",)),
                              (policy_check, ("level_floor",))):
            for name in names:
                self.assertFalse(hasattr(module, name), "%s.%s" % (module.__name__, name))

    def test_one_table_for_every_graded_module(self):
        self.assertEqual(structure_limits.LIMITS._asdict(),
                         {"function_lines": 20, "file_lines": 500, "params": 4, "nesting": 3, "cyclomatic": 10,
                          "statements": 20, "line_length": 160})

    def test_the_two_findings_name_the_module_and_the_value(self):
        carried = obsolete_level.carriers({"//a:b": {"level": "L2"}, "//c:d": {}, "//e:f": {"level": 1}})
        self.assertEqual(carried, [("//a:b", "L2"), ("//e:f", 1)])
        found = obsolete_level.findings(obsolete_level.OBSOLETE_RULE, carried)
        self.assertEqual([(f["rule"], f["severity"], f["module"], f["value"]) for f in found],
                         [("level-key-obsolete", "error", "//a:b", "'L2'"), ("level-key-obsolete", "error", "//e:f", "1")])


if __name__ == "__main__":
    unittest.main()
