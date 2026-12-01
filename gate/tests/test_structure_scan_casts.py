"""Pointer-cast facts of the structure scanner (T040), on a real clang AST (data in test_structure_cast_asts)."""

import json
import os

from rigor_lib import structure_scan
from tests.helpers import TempDirTestCase
from tests.test_structure_cast_asts import AST, FILES, INCLUDES


class CastScanCase(TempDirTestCase):
    def facts(self):
        base = str(self.sub("casts"))
        for name, text in FILES.items():
            with open(os.path.join(base, name), "w", encoding="utf-8") as handle:
                handle.write(text)
        ast = json.loads(AST.replace("@D@", base))
        return structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, INCLUDES.replace("@D@", base),
                                         structure_scan.Files([], output_root=structure_scan.load_cscan().OutputRoot("v2", str(self.tmp)), product_cell="root", product_root="."))

    def casts(self, name):
        found = {f["name"]: f for f in self.facts()["functions"]}
        return [(c["line"], c["kind"], c["from"], c["to"]) for c in found[name]["pointer_casts"]]

    def kinds(self, name):
        return [c[1] for c in self.casts(name)]


class PointerCastScanTest(CastScanCase):
    def test_a_byte_pointer_cast_to_an_object_pointer_is_byte_to_object(self):
        self.assertEqual(self.casts("bytes")[0], (10, "byte-to-object", "uint8_t *", "struct hdr *"))

    def test_void_and_signed_byte_sources_are_byte_to_object_too(self):
        self.assertEqual(self.kinds("bytes")[:2], ["byte-to-object", "byte-to-object"])

    def test_casts_to_void_or_a_byte_pointer_and_null_are_not_facts(self):
        # lines 12 to 16 and 17 of the source: (char *), (s8 *), (void *), (uint8_t *), (const struct *), (int *)0
        self.assertEqual([c[0] for c in self.casts("bytes")], [10, 11])

    def test_the_implicit_void_pointer_assignment_is_not_a_fact(self):
        self.assertEqual(self.casts("on_int"), [])

    def test_object_to_other_object_is_unrelated_and_the_same_type_is_not_a_fact(self):
        self.assertEqual(self.kinds("objects"), ["unrelated-object", "unrelated-object"])

    def test_function_pointer_casts_to_functions_and_objects_and_back(self):
        self.assertEqual(self.kinds("funcs"), ["function-pointer"] * 3)

    def test_pointer_integer_casts_both_ways(self):
        self.assertEqual(self.kinds("ints"), ["pointer-to-integer", "integer-to-pointer", "pointer-to-integer"])

    def test_a_cast_in_an_initialiser_is_a_unit_fact_and_a_null_function_pointer_is_not(self):
        top = [(c["line"], c["kind"]) for c in self.facts()["pointer_casts"]]
        self.assertEqual(top, [(7, "pointer-to-integer")])
