"""Integer-cast facts of the structure scanner (T069), on a real clang AST (data in test_structure_intcast_asts)."""

import json
import os

from rigor_lib import cscan, structure_scan
from tests.helpers import TempDirTestCase
from tests.test_structure_intcast_asts import AST, FILES, INCLUDES


class IntCastScanCase(TempDirTestCase):
    def facts(self):
        base = str(self.sub("intcasts"))
        for name, text in FILES.items():
            with open(os.path.join(base, name), "w", encoding="utf-8") as handle:
                handle.write(text)
        ast = json.loads(AST.replace("@D@", base))
        return structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, INCLUDES.replace("@D@", base),
                                         structure_scan.Files([], output_root=structure_scan.load_cscan().OutputRoot("v2", str(self.tmp)), product_cell="root", product_root="."))

    def casts(self, name):
        found = {f["name"]: f for f in self.facts()["functions"]}
        return [(c["kind"], c["from"], c["to"]) for c in found[name]["int_casts"]]


class IntCastScanTest(IntCastScanCase):
    def test_size_t_to_u16_is_narrowing(self):
        self.assertEqual(self.casts("shrink"), [("narrowing", "unsigned long", "unsigned short")])

    def test_float_to_int_and_int_to_enum_and_int_to_bool(self):
        self.assertEqual([c[0] for c in self.casts("tof")], ["float-to-int"])
        self.assertEqual([c[0] for c in self.casts("decode")], ["to-enum"])
        self.assertEqual([c[0] for c in self.casts("tobool")], ["to-bool"])

    def test_constants_that_fit_and_widenings_are_not_facts(self):
        for name in ("fits", "wide", "sign", "same", "fromenum"):
            self.assertEqual(self.casts(name), [], name)

    def test_a_constant_that_does_not_fit_is_a_fact(self):
        self.assertEqual([c[0] for c in self.casts("big")], ["narrowing"])
        self.assertEqual([c["kind"] for c in self.facts()["int_casts"]], ["narrowing"])

    def test_an_enum_to_a_byte_is_narrowing(self):
        self.assertEqual([c[0] for c in self.casts("enum8")], ["narrowing"])


class GateTreeCastTest(TempDirTestCase):
    """T069: a cast the compiler read from the gate's own tree (the checked conversions of `rt/conv.h`) is not the
    product's; the same cast in the product's text, or under a product path that copies the marker, is a fact."""

    def facts(self, markers):
        from tests import test_structure_conv_asts as data
        base = str(self.sub("convtree"))
        for name, text in data.FILES.items():
            path = os.path.join(base, name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as handle:
                handle.write(text)
        ast = json.loads(data.AST.replace("@D@", base))
        # `base` is the project root, the action's working directory (#317): its `buck-out/v2` is the real output root
        files = structure_scan.Files([], (), markers, output_root=cscan.OutputRoot("v2", base), product_cell="root", product_root=".")
        return structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, data.INCLUDES.replace("@D@", base),
                                         files)

    def casting(self, markers):
        return sorted(f["name"] for f in self.facts(markers)["functions"] if f["int_casts"])

    def test_a_cast_in_the_gate_tree_is_not_a_fact(self):
        from tests import test_structure_conv_asts as data
        self.assertEqual(self.casting(data.GATE_MARKERS), ["mine", "via_own", "via_spoof"])

    def test_without_the_marker_only_another_cell_is_the_gate(self):
        self.assertEqual(self.casting([]), ["mine", "via_own", "via_root", "via_spoof"])

    def test_the_functions_are_still_reported(self):
        from tests import test_structure_conv_asts as data
        names = sorted(f["name"] for f in self.facts(data.GATE_MARKERS)["functions"])
        self.assertEqual(names, ["mine", "via_gate", "via_own", "via_root", "via_spoof"])

    def test_is_gate(self):
        # The one walk of #317 (`cscan.is_gate_path` under the real output root); the scanner has no copy of its own.
        self.assertFalse(hasattr(structure_scan, "is_gate_path") or hasattr(structure_scan, "output_tree"))
        markers = ["/root/rt/__conv__/"]
        self.assertTrue(structure_scan.Files([], product_cell="root", product_root=".").is_gate("buck-out/v2/gen/gate/0123456789abcdef/rt/__conv__/h/rt/conv.h"))
        self.assertTrue(structure_scan.Files([], (), markers, product_cell="root", product_root=".").is_gate(
            "buck-out/v2/art/root/rt/__conv__/0123456789abcdef/h/rt/conv.h"))
        for path in ("buck-out/v2/art/root/rt/__conv__/0123456789abcdef/h/rt/conv.h",   # no marker given
                     "buck-out/v2/art/root/x/root/rt/__conv__/h/rt/conv.h", "rt/conv.h", "a/gate/rt/__conv__/rt/conv.h",
                     "buck-out/v2/tmp/root/rt/__conv__/x/rt/conv.h", "buck-out/v2/gen/root/0123456789abcdef/p/a.c",
                     # round 2 finding 1: a `buck-out` segment that is not the real output root is a plain directory
                     "x/buck-out/v2/gen/gate/0123456789abcdef/rt/__conv__/h/rt/conv.h", "core/buck-out/v2/gen/gate/a.c"):
            with self.subTest(path=path):
                self.assertFalse(structure_scan.Files([], (), markers if "x/root" in path else [], product_cell="root", product_root=".").is_gate(path))
