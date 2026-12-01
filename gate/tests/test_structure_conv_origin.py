"""T069, the round-2 findings of #313 on the conversion helpers' casts: a cast is the gate's only when the compiler read it
from the action's real output root under the gate's cell or header tree (#317: `cscan.OutputRoot`, `cscan.is_gate_path`,
the one walk), and a `buck-out` path segment in a product never enters the tree. Real clang AST in
tests/test_structure_conv_origin_asts.py."""

import json
import os
import unittest

from rigor_lib import cscan, product_layout, structure_scan
from tests.helpers import TempDirTestCase
from tests import test_structure_conv_origin_asts as data

GATE_MARKER = "/gate/rt/__conv__/"     # rules/structure.bzl's marker of `gate//rt:conv` in a product grade
SPOOF_SOURCE = data.SRC                # core/buck-out/v2/gen/gate/evil.c
SPOOF_HEADER = [n for n in data.FILES if n.startswith("core/") and n.endswith(".h")][0]
GATE_HEADER = [n for n in data.FILES if n.startswith("buck-out/v2/gen/gate/")][0]
OWN_HEADER = [n for n in data.FILES if n.startswith("buck-out/v2/gen/root/")][0]


class Scan(TempDirTestCase):
    def facts(self):
        base = str(self.sub("origin"))
        for name, text in data.FILES.items():
            path = os.path.join(base, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as handle:
                handle.write(text)
        ast = json.loads(data.AST.replace("@D@", base))
        # `base` is the project root, the action's working directory: its `buck-out/v2` is the real output root
        files = structure_scan.Files([], (), [GATE_MARKER], output_root=cscan.OutputRoot("v2", base), product_cell="root", product_root=".")
        return structure_scan.unit_facts("//core:core", os.path.join(base, SPOOF_SOURCE), ast,
                                         data.INCLUDES.replace("@D@", base), files)

    def casts(self):
        return {f["name"]: [(c["kind"], c["from"], c["to"]) for c in f["int_casts"]] for f in self.facts()["functions"]}


class BuckOutSegment(Scan):
    """Finding 1: a product source and a header under `core/buck-out/v2/gen/gate/` used to count as the gate's tree (the
    first `buck-out` of the path was taken as the real one), so their casts were dropped."""

    def test_their_casts_are_facts(self):
        found = self.casts()
        self.assertEqual(found["evil"], [("narrowing", "unsigned long", "unsigned short")])
        self.assertEqual(found["via_spoof"], [("narrowing", "unsigned long", "unsigned short")])

    def test_only_the_real_gate_tree_is_the_gates(self):
        found = self.casts()
        self.assertEqual(found["via_gate"], [])
        self.assertEqual(sorted(found), ["evil", "recast", "same", "via_gate", "via_own", "via_spoof"])

    def test_the_paths(self):
        root = cscan.OutputRoot("v2", "/w")
        for path in (SPOOF_SOURCE, SPOOF_HEADER, "/w/" + SPOOF_SOURCE, "/w/" + SPOOF_HEADER):
            with self.subTest(path=path):
                self.assertIsNone(cscan.output_tree(path, root))
                self.assertFalse(cscan.is_gate_path(path, "root", [GATE_MARKER], root))
                self.assertFalse(structure_scan.Files([], (), [GATE_MARKER], output_root=root, product_cell="root", product_root=".").is_gate(path))
        self.assertTrue(cscan.is_gate_path("/w/" + GATE_HEADER, "root", [GATE_MARKER], root))

    def test_tree_assembly_refuses_them(self):
        # #317: `product_layout.ALWAYS_EXCLUDED` holds `**/buck-out/**`, so such a file never reaches the scanner
        config = product_layout.ProductConfig("p", [("core/**", product_layout.globs.compile_glob("core/**"))], [])
        for path in (SPOOF_SOURCE, SPOOF_HEADER):
            with self.subTest(path=path):
                self.assertTrue(product_layout.is_gate_excluded(path))
                self.assertEqual(product_layout.classify(config, path), product_layout.EXCLUDED_BY_GATE)
        found = product_layout.coverage_findings(config, [(SPOOF_SOURCE, "100644"), (SPOOF_HEADER, "100644"),
                                                          ("core/core.c", "100644")], [])
        self.assertEqual(sorted((rule, path) for rule, path, _ in found),
                         sorted((product_layout.IGNORED_CODE, p) for p in (SPOOF_SOURCE, SPOOF_HEADER)))


class ProductConvTree(Scan):
    """Finding 2 at the scanner: the header tree of a product package `//rt:conv` (`buck-out/v2/gen/root/.../rt/__conv__/`)
    is the product's in a product grade, where the gate's marker names the cell `gate`."""

    def test_its_casts_are_facts(self):
        self.assertEqual(self.casts()["via_own"], [("narrowing", "unsigned long", "unsigned short")])
        root = cscan.OutputRoot("v2", "/w")
        self.assertEqual(cscan.output_tree(OWN_HEADER, root)[:2], ("gen", "root"))
        self.assertFalse(cscan.is_gate_path(OWN_HEADER, "root", [GATE_MARKER], root))


class EnumToEnum(Scan):
    """Finding 3: a cast from one enum type to another can make a value no enumerator of the target has (UB-05)."""

    def test_it_is_to_enum(self):
        self.assertEqual(self.casts()["recast"], [("to-enum", "enum a", "enum b")])

    def test_a_cast_to_the_same_enum_is_no_fact(self):
        # clang gives `(enum a)x` with `x` an `enum a` the cast kind NoOp: nothing is converted
        self.assertEqual(self.casts()["same"], [])


if __name__ == "__main__":
    unittest.main()
