"""Union facts of the structure scanner (T041), on a real clang AST (data in test_structure_union_asts)."""

import json
import os

from rigor_lib import structure_scan
from tests.helpers import TempDirTestCase
from tests.test_structure_union_asts import AST, FILES, INCLUDES


class UnionScanTest(TempDirTestCase):
    def facts(self):
        base = str(self.sub("unions"))
        for name, text in FILES.items():
            with open(os.path.join(base, name), "w", encoding="utf-8") as handle:
                handle.write(text)
        ast = json.loads(AST.replace("@D@", base))
        return structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, INCLUDES.replace("@D@", base),
                                         structure_scan.Files([], output_root=structure_scan.load_cscan().OutputRoot("v2", str(self.tmp)), product_cell="root", product_root="."))

    def test_a_union_member_right_after_an_enum_member_is_tagged_also_through_a_typedef_and_when_anonymous(self):
        found = {(u["line"], u["tagged"]) for u in self.facts()["unions"]}
        self.assertEqual({line for line, tagged in found if tagged}, {4, 5, 6})

    def test_other_unions_are_untagged(self):
        # line 7: the preceding member is an int; 8: another member sits between; 9: a union outside any struct
        found = {(u["line"], u["tagged"]) for u in self.facts()["unions"]}
        self.assertEqual({line for line, tagged in found if not tagged}, {7, 8, 9})

    def test_a_union_in_a_function_body_is_a_fact_of_the_function(self):
        funcs = {f["name"]: f for f in self.facts()["functions"]}
        self.assertEqual([(u["line"], u["tagged"]) for u in funcs["body"]["unions"]], [(10, False)])

    def test_the_unit_holds_every_union_outside_functions_once(self):
        self.assertEqual(len(self.facts()["unions"]), 6)
