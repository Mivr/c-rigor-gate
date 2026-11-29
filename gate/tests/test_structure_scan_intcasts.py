"""Integer-cast facts of the structure scanner (T069), on a real clang AST (data in test_structure_intcast_asts)."""

import json
import os

from rigor_lib import structure_scan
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
                                         structure_scan.Files([]))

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
