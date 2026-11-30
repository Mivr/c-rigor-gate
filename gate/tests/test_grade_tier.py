"""T137: the tier of a grade. Since #31 there are no levels, so no mutation can only report and no tier defers one."""

import unittest
from types import SimpleNamespace

from rigor_lib import grade_mutants, grade_tier


def grading(tier):
    return SimpleNamespace(args=SimpleNamespace(tier=tier))


class Tiers(unittest.TestCase):
    def test_nightly_is_the_default_and_adds_no_metadata(self):
        for tier in ("nightly", None):
            self.assertEqual(grade_tier.metadata(grading(tier)), {})
        self.assertEqual(grade_tier.tier_of(SimpleNamespace(args=SimpleNamespace())), "nightly")

    def test_merge_names_itself_and_defers_nothing(self):
        self.assertEqual(grade_tier.metadata(grading("merge")), {"tier": "merge"})
        self.assertFalse(hasattr(grade_tier, "split"))
        self.assertNotIn("level", grade_mutants.Module.__dataclass_fields__)


class Parser(unittest.TestCase):
    def test_the_tiers_and_the_default(self):
        self.assertEqual(grade_tier.TIERS, ("merge", "nightly"))
        self.assertEqual(grade_tier.DEFAULT, "nightly")


if __name__ == "__main__":
    unittest.main()
