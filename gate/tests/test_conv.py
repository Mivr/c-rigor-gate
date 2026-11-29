"""T069: `gate//rt:conv` (the checked conversions) is accepted by every gate that looks at dependencies, like
`gate//rt:require`, and by nothing wider; it gets none of `rt:require`'s trap allowance."""

import os
import re
import unittest
from types import SimpleNamespace

from rigor_lib import facts_rt, facts_third_party, layering, layering_check, structure
from tests.helpers import GATE_DIR
from tests.test_facts import CTEST, facts, unit
from tests.test_layering import GOOD, THIRD, mod, world
from tests.test_require import Gates, trap_unit
from tests import test_require

CONV = "gate//rt:conv"


class BuckFiles(test_require.TempDirTestCase):
    rules = test_require.BuckFiles.rules

    def test_a_library_a_binary_and_a_test_may_name_it(self):
        for macro in ("c_library", "c_binary", "c_test"):
            with self.subTest(macro=macro):
                self.assertEqual(self.rules('%s(name = "a", srcs = ["a.c"], deps = ["%s", ":b"])\n' % (macro, CONV)),
                                 (0, []))

    def test_a_library_may_export_it_next_to_require(self):
        self.assertEqual(self.rules('c_library(name = "a", srcs = ["a.c"], exported_deps = ["%s", "gate//rt:require"])\n'
                                    % CONV), (0, []))

    def test_nothing_else_of_the_gate_cell_is_accepted(self):
        for label in ("gate//rt:conv2", "gate//rt:convert", "gate//rt:conv_facts", "gate//rt/sub:conv", "gate//rt:Conv",
                      "gate//rt:conv "):
            with self.subTest(label=label):
                self.assertEqual(self.rules('c_library(name = "a", srcs = ["a.c"], deps = ["%s"])\n' % label)[0], 1)

    def test_other_macros_may_not_name_it(self):
        code, rules = self.rules('c_fuzz(name = "f", srcs = ["f.c"], deps = ["%s"])\n' % CONV)
        self.assertEqual((code, rules), (1, ["bad-argument"]))


class Semantic(Gates):
    def test_the_trap_allowance_is_rt_require_alone(self):
        found = self.rules("semantic-suppressions", [facts("//p:lib", [trap_unit()], deps=[CONV]), CTEST], None)
        self.assertEqual(found, [("forbidden-builtin", "__builtin_trap")])


class Symbols(Gates):
    def test_no_facts_and_no_policy_entry_needed(self):
        for dep in (CONV, "//rt:conv"):
            with self.subTest(dep=dep):
                found = self.rules("symbols", [facts("//p:lib", [unit(defined=["lib_f"])], deps=[dep]), CTEST], 0)
                self.assertEqual(found, [])

    def test_its_facts_may_be_present(self):
        found = self.rules("symbols", [facts("//p:lib", [unit(defined=["lib_f"])], deps=[CONV]),
                                         facts("//rt:conv", []), CTEST], 0)
        self.assertEqual(found, [])


class Layering(unittest.TestCase):
    def test_its_facts_are_outside_the_contract(self):
        world_ = world(mod("//lib/base/core:core", ["//rt:conv"], ["core_add"]), mod("//rt:conv", [], []))
        result = layering_check.run(world_, layering.load(GOOD), frozenset(), THIRD)
        self.assertEqual([f["rule"] for f in result.findings if f["rule"] != "contract-stale"], [])
        self.assertEqual(result.metadata["modules"], 1)


class Structure(unittest.TestCase):
    def test_no_facts_needed(self):
        deps = {"//p:lib": SimpleNamespace(deps=("//rt:conv", CONV))}
        self.assertEqual(structure.consistency_findings(deps, {"//p:lib": "L3"}, frozenset()), [])

    def test_other_gate_like_labels_still_need_facts(self):
        deps = {"//p:lib": SimpleNamespace(deps=("//rt:conv_x", "//rt:convert"))}
        found = structure.consistency_findings(deps, {"//p:lib": "L3"}, frozenset())
        self.assertEqual(sorted(f["dep"] for f in found), ["//rt:conv_x", "//rt:convert"])


class Labels(unittest.TestCase):
    def test_spellings(self):
        self.assertTrue(all(facts_rt.is_runtime(x) for x in ("//rt:conv", CONV, "//rt:require", "gate//rt:require")))
        self.assertFalse(any(facts_rt.is_runtime(x) for x in ("//rt:conv2", "rt:conv", "x//rt:conv", "", "gate//rt:")))
        self.assertFalse(facts_rt.is_require(CONV) or facts_rt.is_require("//rt:conv"))

    def test_split_drops_it_and_keeps_the_rest(self):
        got = facts_third_party.split({"//rt:conv": SimpleNamespace(kind="c_library"),
                                       "//p:lib": SimpleNamespace(kind="c_library")}, THIRD)
        self.assertEqual((sorted(got[0]), got[1], got[2]), (["//p:lib"], {}, []))


class Header(unittest.TestCase):
    """The header itself: every helper is a hand-written static inline function (a function a macro made would be an
    `unmutated-function` of every L3 module that reads it), returns the status and casts at most once."""

    def text(self):
        with open(os.path.join(GATE_DIR.parent, "rt", "conv.h"), encoding="utf-8") as handle:
            return handle.read()

    def test_helpers_are_plain_static_inline_functions(self):
        text = self.text()
        heads = re.findall(r"^static inline enum conv_status (conv_[a-z0-9_]+)\(", text, re.M)
        self.assertGreaterEqual(len(heads), 20)
        self.assertIn("conv_size_to_u16", heads)
        self.assertEqual(len(heads), len(set(heads)))
        self.assertNotIn("#define conv", text)
        self.assertEqual(text.count("return CONV_OK;"), len(heads))
        self.assertEqual(text.count("return CONV_RANGE;"), len(heads))


if __name__ == "__main__":
    unittest.main()
