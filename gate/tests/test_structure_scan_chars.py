"""Plain-char facts of the structure scanner (T048), on a real clang AST (data in test_structure_char_asts)."""

import json
import os

from rigor_lib import structure_scan
from tests.helpers import TempDirTestCase
from tests.test_structure_char_asts import AST, FILES, INCLUDES


class CharScanTest(TempDirTestCase):
    def facts(self):
        base = str(self.sub("chars"))
        for name, text in FILES.items():
            with open(os.path.join(base, name), "w", encoding="utf-8") as handle:
                handle.write(text)
        ast = json.loads(AST.replace("@D@", base))
        unit = structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, INCLUDES.replace("@D@", base),
                                         structure_scan.Files([], output_root=structure_scan.load_cscan().OutputRoot("v2", str(self.tmp)), product_cell="root", product_root="."))
        return {f["name"]: [(s["line"], s["context"]) for s in f["plain_chars"]] for f in unit["functions"]}

    def test_the_issue_canary_is_a_comparison(self):
        self.assertEqual(self.facts()["high"], [(2, "comparison")])

    def test_arithmetic_shift_index_and_widening_have_their_own_context(self):
        found = self.facts()
        self.assertEqual(found["arith"], [(3, "arithmetic")])
        self.assertEqual(found["shift"], [(4, "shift")])
        self.assertEqual(found["index_of"], [(5, "index")])
        self.assertEqual(found["widen"], [(6, "conversion")])
        self.assertEqual(found["widen_long"], [(7, "conversion")])

    def test_increment_compound_assignment_and_negation(self):
        found = self.facts()
        self.assertEqual(found["bump"], [(8, "arithmetic")])
        self.assertEqual(found["neg"], [(9, "arithmetic")])

    def test_equality_against_ascii_or_char_and_call_arguments_are_allowed(self):
        found = self.facts()
        self.assertEqual(found["pass"], [])
        self.assertEqual(found["same"], [])

    def test_equality_against_a_high_constant_is_not_allowed(self):
        self.assertEqual(self.facts()["high_eq"], [(11, "comparison")])

    def test_bytes_and_casts_to_unsigned_char_are_clean(self):
        found = self.facts()
        self.assertEqual(found["bytes"], [])
        self.assertEqual(found["narrow"], [])
        self.assertEqual(found["viaB"], [])

    def test_a_typedef_of_char_is_still_plain_char(self):
        self.assertEqual(self.facts()["viaT"], [(17, "comparison")])
