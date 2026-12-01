"""#361: the product as a named cell. The gate names the product's cell of a grading tree (`rigor grade --product-cell`,
`cells`); no result depends on the name, and the #317 properties hold whatever it is: a file is the gate's only when the
action's real output root puts it in a cell other than the product's, and a label without a cell is the product's.
selftest/grade.sh grades canaries under the names `root`, `product` and `cn_x` and compares every result file."""

import json
import os
import pathlib
import subprocess
import sys
import unittest
from unittest import mock

from rigor_lib import buckfiles, cells, cscan, facts_rt, grade_build, grade_context, grade_tree, mutants_gate
from rigor_lib import structure_scan
from rigor_lib.errors import InternalError
from tests.helpers import GATE_DIR, TempDirTestCase, run_rigor
from tests.test_cscan import buck_out
from tests.test_cscan import ROOT, mark

NAMES = ("root", "product", "cn_x")
HASH = "0123456789abcdef"
GATE_HEADER = "buck-out/v2/art/gate/%s/rt/__require__/buck-headers/rt/require.h" % HASH
TRAP = "static inline void f(_Bool c) {\n    if (!c) {\n        __builtin_trap();\n    }\n}\n"
SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
STRUCTURE = str(GATE_DIR / "rigor_lib" / "structure_scan.py")
RULES = GATE_DIR.parent / "rules"
GATE_CONFIG = (b"[cells]\n  root = .\n\n[buck2_re_client]\nengine_address = a\n\n[http]\n  connect_timeout_ms = 1\n")


def product_header(cell):
    """A product header as the compiler reads it through Buck2's header tree of the cell `cell`."""
    return "buck-out/v2/art/%s/%s/core/__core__/buck-headers/core/x.h" % (cell, HASH)


def trap_flags(header, cell):
    """The `gate` flags of the trap facts when a.c includes `header`, scanned as a target of the cell `cell`."""
    collector = cscan.Collector((ROOT,), (), (), product_cell=cell, product_root=".")
    collector.scan(mark("a.c") + mark(header, 1, " 1") + TRAP + mark("a.c", 2, " 2") + "int g(void) { return 1; }\n")
    return [i["gate"] for i in collector.result()["identifiers"] if i["name"] == "__builtin_trap"]


class Names(unittest.TestCase):
    def test_the_gate_names_the_cell_and_never_one_of_the_trees_other_cells(self):
        for name in NAMES:
            self.assertEqual(cells.checked(name), name)
        for name in cells.RESERVED + ("", "Product", "1x", "a-b", "a/b", "a b", "x" * 33, None, 3):
            with self.subTest(name=name), self.assertRaises(InternalError):
                cells.checked(name)

    def test_the_default_is_not_the_display_spelling(self):
        # every grade translates, so a missed translation fails the canary pack instead of hiding behind `root`
        self.assertNotEqual(cells.DEFAULT, cells.DISPLAY)
        self.assertEqual(cells.checked(cells.DEFAULT), "product")

    def test_rigor_grade_refuses_a_reserved_name_before_it_reads_anything(self):
        done = run_rigor(["grade", "--product-repo", "r", "--base", "b", "--head", "h", "--task", "t", "--product", "p",
                          "--work", "w", "--out", "o", "--product-cell", "gate"])
        self.assertEqual(done.code, 2)
        self.assertIn("not a product cell name", done.stderr)


class Translation(unittest.TestCase):
    def test_labels_given_to_buck2_are_in_the_cells_real_name(self):
        for name in NAMES:
            self.assertEqual(cells.buck_label("root//core:core_facts[calls]", name), name + "//core:core_facts[calls]")
            for other in ("gate//ctest:ctest", "toolchains//:linux_release", "kind(c_facts, //...)", "--keep-going"):
                self.assertEqual(cells.buck_label(other, name), other)

    def test_labels_buck2_prints_are_written_as_results_write_them(self):
        text = ('cn_x//core:core_facts\n{"cn_x//p:a": {"deps": ["cn_x//q:b", "gate//ctest:ctest"]}}\n'
                "x_cn_x//a:b xcn_x//a:b buck-out/v2/art/cn_x/0/core/x.h `cn_x//a:b`\n")
        self.assertEqual(cells.displayed(text, "cn_x"),
                         'root//core:core_facts\n{"root//p:a": {"deps": ["root//q:b", "gate//ctest:ctest"]}}\n'
                         "x_cn_x//a:b xcn_x//a:b buck-out/v2/art/cn_x/0/core/x.h `root//a:b`\n")
        self.assertEqual(cells.displayed(text, "root"), text)


class GeneratedConfig(unittest.TestCase):
    def test_the_product_is_the_named_cell_in_its_directory_beside_the_scaffold(self):
        # #402: the tree's root is the gate-owned scaffold cell; the product is the cell `<name>` in the directory `<name>/`
        for name in NAMES:
            text = grade_tree.generated_buckconfig(GATE_CONFIG, name).decode()
            self.assertTrue(text.startswith("[cells]\n  project = .\n  %s = %s\n  gate = gate\n" % (name, name)), text)
            self.assertIn("target_platform_detector_spec = target:%s//...->toolchains//:linux_release\n" % name, text)
            self.assertEqual(text.count(" = .\n"), 1)
        # the scaffold's own name, its directory for generated packages and a path Buck2 ignores at the root (#402)
        for name in ("gate", "toolchains", "prelude", "none", "config", "project", "grade", "cache"):
            with self.subTest(name=name), self.assertRaises(InternalError):
                grade_tree.generated_buckconfig(GATE_CONFIG, name)


class Boundary(TempDirTestCase):
    """`grade_build` is the one place the driver talks to Buck2: labels go out in the cell's name and come back as
    results write them, from the command's output and from the build report."""

    def run_buck(self, cell, stdout):
        tree = str(self.sub("tree-" + cell))
        grade_context.set_tree_cell(tree, cell)
        done = subprocess.CompletedProcess([], 0, stdout.encode(), ("error in %s//p:a\n" % cell).encode())
        with mock.patch.object(grade_build.subprocess, "run", return_value=done) as ran:
            result = grade_build._run_buck(tree, ["build", "root//p:a", "root//p:a[calls]", "gate//ctest:ctest"])
        return ran.call_args.args[0][2:], result

    def test_a_command_sees_the_real_name_and_the_driver_never_does(self):
        for name in NAMES:
            argv, (code, out, err) = self.run_buck(name, "%s//p:a\n%s//q:b\n" % (name, name))
            self.assertEqual(argv, ["build", name + "//p:a", name + "//p:a[calls]", "gate//ctest:ctest"])
            self.assertEqual((code, out, err), (0, "root//p:a\nroot//q:b\n", "error in root//p:a\n"))

    def test_buck2_runs_in_the_products_directory(self):
        # #402: a pattern without a cell (`kind(x, //...)`, `//gate-oracle:replay`) is the product cell's, as it was with
        # the product at the tree's root; the pinned client is the tree's gate copy
        for name in NAMES:
            tree = str(self.sub("tree-" + name))
            grade_context.set_tree_cell(tree, name)
            done = subprocess.CompletedProcess([], 0, b"", b"")
            with mock.patch.object(grade_build.subprocess, "run", return_value=done) as ran:
                grade_build._run_buck(tree, ["uquery", "//..."])
            self.assertEqual(ran.call_args.kwargs["cwd"], os.path.join(tree, name))
            self.assertEqual(ran.call_args.args[0][:2], ["bash", os.path.join(tree, "gate", "tools", "buck2")])
            self.assertEqual(grade_context.product_dir(tree), os.path.join(tree, name))

    def test_a_tree_this_process_did_not_assemble_has_no_cell(self):
        with mock.patch.object(grade_build.subprocess, "run") as ran, self.assertRaises(InternalError):
            grade_build._run_buck(str(self.sub("stray")), ["uquery", "//..."])
        ran.assert_not_called()

    def test_the_build_report_is_keyed_as_results_write_labels(self):
        report = self.tmp / "report.json"
        for name in NAMES:
            tree = str(self.sub("tree-" + name))
            grade_context.set_tree_cell(tree, name)
            report.write_text(json.dumps({"results": {name + "//p:a": {"success": "SUCCESS"},
                                                      "gate//t:x": {"success": "FAIL"}}}))
            self.assertEqual(grade_build.read_report(str(report), tree),
                             {"root//p:a": {"success": "SUCCESS"}, "gate//t:x": {"success": "FAIL"}})


class GateOwnedFiles(TempDirTestCase):
    """#317 under any name: a file is the gate's when it is in another cell than the product's, never by a spelling."""

    def test_the_products_header_is_the_products_and_the_gates_is_the_gates(self):
        for name in NAMES:
            with self.subTest(cell=name):
                self.assertEqual(trap_flags(product_header(name), name), [False])
                self.assertEqual(trap_flags(GATE_HEADER, name), [True])
                self.assertFalse(cscan.is_gate_path(product_header(name), name))
                files = structure_scan.Files([], (), (), product_cell=name, product_root=".")
                self.assertFalse(files.is_gate(product_header(name)))
                self.assertTrue(files.is_gate(GATE_HEADER))

    def test_the_cell_is_what_decides(self):
        # the same product header, judged with the name of another cell, would be the gate's: the name is load-bearing
        self.assertEqual(trap_flags(product_header("cn_x"), "root"), [True])
        self.assertEqual(trap_flags(product_header("root"), "product"), [True])

    def test_no_product_cell_decides_nothing(self):
        for cell in ("", None):
            with self.subTest(cell=cell), self.assertRaises(ValueError):
                cscan.is_gate_path(GATE_HEADER, cell)

    def test_a_mutant_report_header_of_the_product_is_reported_under_any_name(self):
        packages = frozenset(["core"])
        for name in NAMES:
            with self.subTest(cell=name):
                self.assertFalse(mutants_gate.outside_product(product_header(name), packages, name))
                self.assertTrue(mutants_gate.outside_product(GATE_HEADER, packages, name))
        self.assertTrue(mutants_gate.outside_product(product_header("cn_x"), packages, "root"))

    def facts(self, cell, header):
        """`cscan.py` as `rules/facts.bzl` runs it for a target of the cell `cell` whose unit includes `header`."""
        pre = self.tmp / "a.i"
        pre.write_text(mark("a.c") + mark(header, 1, " 1") + TRAP + mark("a.c", 2, " 2"), encoding="utf-8")
        nm = self.tmp / "nm"
        nm.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
        nm.chmod(0o755)
        out = "buck-out/v2/art/%s/%s/p/__a_facts__/facts.json" % (cell, HASH)
        os.makedirs(self.tmp / os.path.dirname(out), exist_ok=True)
        argv = [sys.executable, "-I", "-B", SCANNER, "--label", "//rt:require", "--kind", "c_library", "--nm", str(nm),
                "--dep", "gate//rt:require", "--dep", "//rt:conv", "--gate-cell", "gate", "--product-cell", cell, "--product-root", ".",
                "--unit", "a.c.o", str(pre), str(pre), "--out", out]
        done = subprocess.run(argv, capture_output=True, text=True, timeout=60, cwd=self.tmp)
        self.assertEqual(done.returncode, 0, done.stderr)
        return json.loads((self.tmp / out).read_text())

    def test_the_facts_action_takes_the_cell_it_is_given(self):
        for name in NAMES:
            with self.subTest(cell=name):
                document = self.facts(name, product_header(name))
                self.assertEqual((document["label"], document["deps"]), ("//rt:require", ["//rt:conv", facts_rt.LABEL]))
                traps = [i["gate"] for u in document["units"] for i in u["identifiers"] if i["name"] == "__builtin_trap"]
                self.assertEqual(traps, [False])
        document = self.facts("cn_x", product_header("root"))
        self.assertEqual([i["gate"] for u in document["units"] for i in u["identifiers"]
                          if i["name"] == "__builtin_trap"], [True])

    def test_the_structure_join_binds_labels_under_any_name(self):
        unit_file = self.tmp / "u.json"
        unit_file.write_text('{"src": "p/a.c"}', encoding="utf-8")
        for name in NAMES:
            out = buck_out(self.tmp, "s-%s.json" % name)   # relative to the working directory, as Buck2 hands it (#402)
            done = subprocess.run([sys.executable, "-I", "-B", STRUCTURE, "combine", "--cscan", SCANNER, "--gate-cell",
                                   "gate", "--product-cell", name, "--product-root", ".", "--label", "//rt:require", "--kind", "c_library",
                                   "--dep", "//rt:conv", "--dep", "gate//rt:conv", "--src", "p/a.c", "--out", out,
                                   str(unit_file)], capture_output=True, text=True, timeout=60, cwd=self.tmp)
            self.assertEqual(done.returncode, 0, done.stderr)
            document = json.loads((self.tmp / out).read_text())
            self.assertEqual((document["label"], document["deps"]), ("//rt:require", ["//rt:conv", "gate//rt:conv"]))


class Labels(unittest.TestCase):
    def test_a_label_without_a_cell_is_the_products_under_any_name(self):
        for name in NAMES:
            with self.subTest(cell=name):
                for rest in cscan.GATE_TARGETS + cscan.GATE_LIBRARIES:
                    self.assertEqual(cscan.bind_label("//" + rest, "gate", name), "//" + rest)
                    self.assertEqual(cscan.bind_label("gate//" + rest, "gate", name), "gate//" + rest)
                    self.assertFalse(cscan.is_gate_label(cscan.bind_label("//" + rest, "gate", name)))
                    self.assertFalse(cscan.is_gate_label(cscan.bind_label(name + "//" + rest, "gate", name)))

    def test_a_rule_that_writes_every_cell_binds_no_label_without_one(self):
        self.assertEqual(cscan.bind_label("root//rt:require", "root", None), facts_rt.LABEL)
        self.assertEqual(cscan.bind_label("//rt:require", "root", None), "//rt:require")

    def test_buckfiles_refuses_a_label_of_any_cell_but_the_allowlists(self):
        allowed, test_allowed = {"gate//third_party/mbedtls:mbedtls"}, set()
        for name in NAMES + ("gate", "toolchains", "prelude"):
            for label in (name + "//a:b", name + "//third_party/mbedtls:mbedtls", name + "//rt:require",
                          "@" + name + "//a:b"):
                if label in allowed or label in facts_rt.LABELS:
                    continue
                with self.subTest(label=label):
                    value = buckfiles.ast.parse(repr([label])).body[0].value
                    self.assertIsNotNone(buckfiles._dep_problem(value, allowed, test_allowed, "c_library"))


class Rules(unittest.TestCase):
    def test_no_rule_takes_the_root_cell_for_the_products(self):
        for path in sorted(RULES.glob("*.bzl")):
            with self.subTest(path=path.name):
                self.assertNotIn('== "root"', path.read_text(encoding="utf-8"))

    def test_the_scanners_are_told_the_product_cell(self):
        facts = (RULES / "facts.bzl").read_text(encoding="utf-8")
        self.assertEqual(facts.count('"--product-cell",'), 3)   # cscan, the calls scan and the inert run
        self.assertIn("if product_cell != ctx.label.cell:", facts)
        self.assertEqual((RULES / "structure.bzl").read_text(encoding="utf-8").count('"--product-cell",'), 2)
        c_rules = (RULES / "c.bzl").read_text(encoding="utf-8")
        self.assertEqual(c_rules.count("product_cell = native.get_cell_name(),"), 2)


if __name__ == "__main__":
    unittest.main()
