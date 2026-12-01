"""Side-effect facts of the structure scanner (T043), on a real clang AST (data in test_structure_effect_asts)."""

import json
import os

from rigor_lib import structure_scan
from tests.helpers import TempDirTestCase
from tests.test_structure_effect_asts import AST, FILES, INCLUDES


class EffectScanTest(TempDirTestCase):
    def facts(self):
        base = str(self.sub("effects"))
        for name, text in FILES.items():
            with open(os.path.join(base, name), "w", encoding="utf-8") as handle:
                handle.write(text)
        ast = json.loads(AST.replace("@D@", base))
        unit = structure_scan.unit_facts("//t:t", os.path.join(base, "SRC.c"), ast, INCLUDES.replace("@D@", base),
                                         structure_scan.Files([], output_root=structure_scan.load_cscan().OutputRoot("v2", str(self.tmp)), product_cell="root", product_root="."))
        return {f["name"]: [(s["line"], s["kind"]) for s in f["side_effects"]] for f in unit["functions"]}

    def test_two_modifications_in_one_full_expression_are_multiple(self):
        found = self.facts()
        self.assertEqual(found["multi"], [(3, "multiple")])
        self.assertEqual(found["chained"], [(4, "multiple")])

    def test_an_assignment_in_an_if_condition_is_a_condition_fact(self):
        self.assertEqual(self.facts()["cond"], [(5, "condition")])

    def test_one_modification_per_statement_is_clean(self):
        # `n = f(); if (n > 0) { n++; } for (n = 0; n < 3; n++) { n += 0; }`
        self.assertEqual(self.facts()["ok"], [])

    def test_an_argument_and_an_operand_of_logic_or_select_are_condition_facts(self):
        found = self.facts()
        self.assertEqual([found[n] for n in ("arg", "logic", "tern")],
                         [[(7, "condition")], [(8, "condition")], [(9, "condition")]])

    def test_loop_conditions_count_but_the_third_clause_of_a_for_does_not(self):
        # while (n--); while (n++ < 3) of a do; for (;n--;); then a comma in the init clause, and in the third
        self.assertEqual(self.facts()["loops"], [(11, "condition"), (12, "condition"), (13, "condition"),
                                                 (14, "multiple"), (15, "multiple")])

    def test_declarators_and_statement_expressions_are_full_expressions_of_their_own(self):
        found = self.facts()
        self.assertEqual(found["decls"], [])
        self.assertEqual(found["stmtexpr"], [])
