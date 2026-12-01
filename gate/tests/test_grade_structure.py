"""Unit tests of the `structure` and `mode-divergence` steps of `rigor grade` that need no Buck2
(selftest/grade.sh and the canaries run the real thing)."""

import os
import tomllib
import unittest
from types import SimpleNamespace
from unittest import mock

from rigor_lib import grade_context, grade_packages, grade_pipeline, grade_structure, modes_judge, structure, structure_judge
from rigor_lib.findings import GateResult
from rigor_lib.errors import InternalError
from tests.helpers import TempDirTestCase


def facts_entry(kind="c_library", srcs=("a.c",), deps=(), unit=None, name="a"):
    return {"kind": kind, "srcs": list(srcs), "facts_deps": list(deps), "facts_name": name,
            "unit": unit or "root//p:" + name}


class Parsing(unittest.TestCase):
    def test_modules_come_from_the_c_facts_attributes(self):
        facts = {"root//p:a_facts": facts_entry(deps=["root//q:b", "gate//ctest:ctest", "other//x:y"]),
                 "root//q:b_facts": facts_entry(srcs=["b.c", "c.c"], name="b")}
        mutsrc = {"root//p:a_mutsrc": {"headers": ["root//p/a.h"]}}
        modules, every = grade_structure.parse_modules(facts, mutsrc)
        self.assertEqual(every, {"//p:a", "//q:b"})
        first = modules[0]
        self.assertEqual((first.label, first.unit, first.kind, first.srcs, first.headers),
                         ("//p:a", "//p:a", "c_library", ("a.c",), ("a.h",)))
        self.assertEqual(first.deps, ("//q:b", "gate//ctest:ctest"))   # a third cell is not ours to graph
        self.assertEqual(modules[1].headers, ())

    def test_a_header_only_module_has_no_target_and_is_no_dependency(self):
        facts = {"root//p:h_facts": facts_entry(srcs=[], name="h"),
                 "root//p:a_facts": facts_entry(deps=["root//p:h"])}
        modules, every = grade_structure.parse_modules(facts, {})
        self.assertEqual([m.label for m in modules], ["//p:a"])
        self.assertEqual(modules[0].deps, ())
        self.assertEqual(every, {"//p:a", "//p:h"})   # but the policy may still name it

    def test_a_fuzz_target_is_known_by_its_name_and_compiled_through_its_unit(self):
        facts = {"root//p:f_facts": facts_entry(kind="c_fuzz", name="f", unit="root//p:f__facts_unit")}
        modules, _ = grade_structure.parse_modules(facts, {})
        self.assertEqual((modules[0].label, modules[0].unit), ("//p:f", "//p:f__facts_unit"))
        self.assertIn('module = "//p:f__facts_unit"', grade_structure.call_text(modules[0]))
        self.assertIn('facts_name = "f"', grade_structure.call_text(modules[0]))

    def test_odd_query_output_is_an_internal_error(self):
        for facts, mutsrc in (
                ([], {}), ({}, []),
                ({"root//p:a_facts": []}, {}),
                ({"root//p:a_facts": dict(facts_entry(), kind="c_other")}, {}),
                ({"root//p:a_facts": dict(facts_entry(), srcs="a.c")}, {}),
                ({"root//p:a_facts": dict(facts_entry(), unit=None)}, {}),
                ({"other//p:a_facts": facts_entry()}, {}),
                ({"root//p:a_facts": facts_entry()}, {"root//p:a_other": {"headers": []}}),
                ({"root//p:a_facts": facts_entry()}, {"root//p:a_mutsrc": {"headers": ["root//q/a.h"]}}),
                ({"root//p:a_facts": facts_entry()}, {"root//p:a_mutsrc": {"headers": ["root//p/"]}})):
            with self.subTest(facts=facts, mutsrc=mutsrc), self.assertRaises(InternalError):
                grade_structure.parse_modules(facts, mutsrc)

    def test_a_root_package_file_has_no_directory(self):
        mutsrc = {"root//:a_mutsrc": {"headers": ["root//a.h"]}}
        modules, _ = grade_structure.parse_modules({"root//:a_facts": facts_entry()}, mutsrc)
        self.assertEqual(modules[0].headers, ("a.h",))
        self.assertEqual(grade_structure.package_of(modules[0]), "")


class Policy(unittest.TestCase):
    def modules(self):
        facts = {"root//p:a_facts": facts_entry(), "root//p:t_facts": facts_entry(kind="c_test", name="t"),
                 "root//p:f_facts": facts_entry(kind="c_fuzz", name="f"),
                 "root//p:n_facts": facts_entry(name="n")}
        return grade_structure.parse_modules(facts, {})[0]

    def test_every_built_module_is_listed_without_a_level(self):
        text = structure_judge.policy_text([m.label for m in self.modules()])
        document = tomllib.loads(text)["module"]
        self.assertEqual(document, {"//p:a": {}, "//p:f": {}, "//p:n": {}, "//p:t": {}})
        self.assertEqual(structure.GATE_ID, grade_structure.structure.GATE_ID)

    def test_allow_unions_is_carried_over_for_the_modules_that_built(self):
        text = structure_judge.policy_text([m.label for m in self.modules()], ["//p:a", "//p:gone"])
        document = tomllib.loads(text)
        self.assertEqual(document["global"], {"allow_unions": ["//p:a"]})
        self.assertIn("//p:a", document["module"])
        self.assertNotIn("global", tomllib.loads(structure_judge.policy_text([m.label for m in self.modules()])))


class Targets(TempDirTestCase):
    """#362: the `c_structure` targets are written into the generated package `gate-structure` of the scaffold cell
    (`grade/<cell>/`), never into the product's BUCK files."""

    def module(self, **kwargs):
        facts = {"root//p:a_facts": facts_entry(**kwargs)}
        return grade_structure.parse_modules(facts, {"root//p:a_mutsrc": {"headers": ["root//p/a.h"]}})[0]

    def tree(self):
        tree = self.sub("tree")
        grade_context.set_tree_cell(str(tree), "product")
        (self.sub("tree/product/p") / "BUCK").write_bytes(b"c_library(name = 'a')\n")
        return tree

    def test_the_target_reads_the_module_as_the_product_writes_it_and_no_file_list(self):
        modules = self.module(deps=["root//q:b", "gate//rt:require"])
        text = grade_structure.build_file_text(modules)
        self.assertTrue(text.startswith('load("@gate//rules:structure.bzl", "c_structure")\n\nc_structure(\n'))
        self.assertIn('    module = "//p:a",\n', text)
        self.assertIn('    deps = ["//q:b", "gate//rt:require"],\n', text)
        self.assertIn('    facts_name = "a",\n', text)
        self.assertNotIn("srcs", text)      # the rule reads the module's own `<name>_csrc`
        self.assertNotIn("headers", text)

    def test_the_package_is_in_the_scaffold_and_the_product_is_not_written(self):
        tree = self.tree()
        modules = self.module()
        grade_structure.write_package(str(tree), modules)
        package = tree / "grade" / "product" / "gate-structure"
        self.assertEqual((package / "BUCK").read_text(encoding="utf-8"), grade_structure.build_file_text(modules))
        self.assertEqual(sorted(os.listdir(str(tree / "product"))), ["p"])
        self.assertEqual(os.listdir(str(tree / "product" / "p")), ["BUCK"])
        self.assertEqual((tree / "product" / "p" / "BUCK").read_bytes(), b"c_library(name = 'a')\n")
        label = grade_structure.target_label(modules[0])
        self.assertEqual(label, "//gate-structure:" + grade_structure.target_name(modules[0]))
        self.assertEqual(grade_packages.label(label, str(tree)),
                         "project//grade/product/gate-structure:" + grade_structure.target_name(modules[0]))
        with self.assertRaises(InternalError):   # once per tree
            grade_structure.write_package(str(tree), modules)

    def test_a_product_directory_named_like_the_package_is_left_alone(self):
        tree = self.tree()
        (self.sub("tree/product/gate-structure") / "BUCK").write_bytes(b"")
        grade_structure.write_package(str(tree), self.module())   # its labels are never named in a result
        self.assertEqual((tree / "product" / "gate-structure" / "BUCK").read_bytes(), b"")

    def test_target_names_come_from_the_label_alone(self):
        (a,) = self.module()
        (b,) = self.module(name="b")
        self.assertEqual(grade_structure.target_name(a), grade_structure.target_name(self.module()[0]))
        self.assertNotEqual(grade_structure.target_name(a), grade_structure.target_name(b))
        self.assertRegex(grade_structure.target_name(a), r"^s_p_a_[0-9a-f]{8}$")

    def test_a_unit_outside_the_package_is_refused_and_nothing_is_written(self):
        tree = self.tree()
        with self.assertRaises(InternalError):
            grade_structure.write_package(str(tree), self.module(unit="root//q:a"))
        self.assertFalse((tree / "grade").exists())


class Gating(unittest.TestCase):
    def grading(self, **status):
        return SimpleNamespace(status=status, tree="/nonexistent")

    def test_both_gates_need_a_clean_build(self):
        for gate in (grade_structure.structure_gate, grade_structure.modes_gate):
            for status in ({}, {"assemble": "PASS"}, {"assemble": "PASS", "build": "FAIL"},
                           {"assemble": "FAIL", "build": "PASS"}):
                self.assertIsNone(gate(self.grading(**status)))

    def test_both_gates_come_after_build_and_before_the_tests(self):
        ids = [gate_id for gate_id, _ in grade_pipeline.GATES]
        # #34: `applicability` reads the structure facts, so it follows them, still before the tests.
        self.assertEqual(ids[ids.index("build") + 1:ids.index("tests-release")],
                         ["structure", "mode-divergence", "applicability"])

    def test_san_twins(self):
        self.assertEqual(modes_judge.twin("root//p:a_facts", "san"), "root//p:a_facts_san")


class ModesFindings(TempDirTestCase):
    def test_a_missing_twin_is_a_finding_and_no_comparison_is_made(self):
        grading = SimpleNamespace(status={"assemble": "PASS", "build": "PASS"}, tree="/t", work=str(self.tmp),
                                  args=SimpleNamespace(uncached=False))
        both = ["root//p:a_facts", "root//p:b_facts"]
        labels = {"c_facts": both, "c_san_facts": ["root//p:a_facts_san"],
                  "c_msan_facts": [label + "_msan" for label in both], "c_tsan_facts": [label + "_tsan" for label in both]}
        with mock.patch.object(grade_structure, "query_labels", lambda tree, expr: labels[expr.split("(")[1].split(",")[0]]), \
                mock.patch.object(grade_structure.grade_sanmodes, "msan_blockers", lambda tree: {}), \
                mock.patch.object(grade_structure, "_build_mode", lambda *a: ([], {"executed_actions": 0, "cached_actions": 0})), \
                mock.patch.object(grade_structure.modes_compare, "run_dirs") as compare:
            result = grade_structure._modes(grading)
        compare.assert_not_called()
        rules = sorted((f["rule"], f["target"], f.get("mode")) for f in result.findings)
        self.assertIn(("missing-san-twin", "root//p:b_facts", None), rules)
        self.assertNotIn("missing-msan-twin", [rule for rule, _, _ in rules])
        self.assertEqual(result.status, "FAIL")


def twins_of(release, mode, existing, blockers):
    """The judge's twins of `mode`, with the labels the planner finds blocked by `blockers` ({module: library})."""
    return modes_judge.twins_of(release, mode, existing, grade_structure.msan_blocked(release, blockers))


class MsanBlockedTwins(unittest.TestCase):
    """`twins_of` skips a module `msan_blockers` names, by the label form buck2 prints (`root//pkg:name_facts`)."""
    RELEASE = ["root//p:a_facts", "root//x:t_facts"]
    BLOCKERS = {"//p:a": None, "//x:t": "X11"}

    def test_a_blocked_module_is_skipped_and_the_rest_keep_their_twin(self):
        twins, found = twins_of(self.RELEASE, "msan", ["root//p:a_facts_msan"], self.BLOCKERS)
        self.assertEqual((twins, found), (["root//p:a_facts_msan"], []))

    def test_a_blocked_module_is_not_skipped_in_another_mode(self):
        for mode in ("san", "tsan"):
            twins, found = twins_of(self.RELEASE, mode, ["root//p:a_facts_" + mode], self.BLOCKERS)
            self.assertEqual(twins, ["root//p:a_facts_" + mode])
            self.assertEqual([(f["rule"], f["target"]) for f in found], [("missing-%s-twin" % mode, "root//x:t_facts")])

    def test_an_unblocked_module_without_a_twin_still_fails(self):
        twins, found = twins_of(self.RELEASE, "msan", [], self.BLOCKERS)
        self.assertEqual(twins, [])
        self.assertEqual([(f["rule"], f["target"]) for f in found], [("missing-msan-twin", "root//p:a_facts")])

    def test_a_module_the_blockers_do_not_name_still_needs_its_twin(self):
        _, found = twins_of(self.RELEASE, "msan", ["root//p:a_facts_msan"], {"//p:a": None})
        self.assertEqual([f["target"] for f in found], ["root//x:t_facts"])

    def test_a_label_not_ending_in_facts_is_internal_error(self):
        with self.assertRaises(grade_structure.InternalError):
            twins_of(["root//p:a"], "msan", [], {})


class MsanBlockedModes(TempDirTestCase):
    def test_a_blocked_module_is_not_built_in_msan_and_does_not_fail(self):
        grading = SimpleNamespace(status={"assemble": "PASS", "build": "PASS"}, tree="/t", work=str(self.tmp),
                                  args=SimpleNamespace(uncached=False))
        both = ["root//p:a_facts", "root//x:t_facts"]
        labels = {"c_facts": both, "c_san_facts": [x + "_san" for x in both],
                  "c_msan_facts": ["root//p:a_facts_msan"], "c_tsan_facts": [x + "_tsan" for x in both]}
        built = []

        def build(g, platform, wanted, tag, directory):
            built.append((tag, list(wanted)))
            return list(wanted), {"executed_actions": 0, "cached_actions": 0}
        with mock.patch.object(grade_structure, "query_labels", lambda tree, expr: labels[expr.split("(")[1].split(",")[0]]), \
                mock.patch.object(grade_structure.grade_sanmodes, "msan_blockers", lambda tree: {"//p:a": None, "//x:t": "X11"}), \
                mock.patch.object(grade_structure, "_build_mode", lambda g, platform, wanted, tag, directory: build(g, platform, wanted, tag, directory)), \
                mock.patch.object(grade_structure, "_release_subset", lambda *a: str(self.tmp / "subset")), \
                mock.patch.object(grade_structure.modes_compare, "run_dirs",
                                  lambda *a: GateResult("mode-divergence", [], {"targets": 2, "units": 3})):
            result = grade_structure._modes(grading)
        self.assertEqual((result.status, result.metadata["msan_units"]), ("PASS", 3))
        self.assertEqual(dict(built)["modes-msan"], ["root//p:a_facts_msan"])


if __name__ == "__main__":
    unittest.main()
