"""`multiple-side-effects` and `side-effect-in-condition` (T043) in `rigor structure`, on hand-made facts."""

from tests.test_structure import StructureCase, func, module, one, unit


def fact(kind, line=3, file="p/a.c"):
    return {"file": file, "line": line, "kind": kind}


def with_effects(label, facts):
    fn = func("f")
    fn["side_effects"] = list(facts)
    return one(label, [fn])


def policy(*labels):
    return "[global]\n" + "".join('[module."%s"]\nlevel = "L3"\n' % label for label in labels)


class EffectTest(StructureCase):
    def test_a_multiple_fact_is_multiple_side_effects(self):
        self.assertEqual(self.rules([with_effects("//p:a", [fact("multiple")])], 1, policy=policy("//p:a")),
                         ["multiple-side-effects"])

    def test_a_condition_fact_is_side_effect_in_condition(self):
        self.assertEqual(self.rules([with_effects("//p:a", [fact("condition")])], 1, policy=policy("//p:a")),
                         ["side-effect-in-condition"])

    def test_both_facts_on_one_line_give_both_findings(self):
        found = self.rules([with_effects("//p:a", [fact("multiple"), fact("condition")])], 1, policy=policy("//p:a"))
        self.assertEqual(found, ["multiple-side-effects", "side-effect-in-condition"])

    def test_the_finding_names_module_and_place(self):
        found = self.findings([with_effects("//p:a", [fact("condition", 7)])], 1, policy=policy("//p:a"))
        self.assertEqual([(f["module"], f["file"], f["line"]) for f in found], [("//p:a", "p/a.c", 7)])

    def test_the_same_place_from_two_functions_is_one_finding(self):
        first, second = func("f"), func("g")
        first["side_effects"] = second["side_effects"] = [fact("multiple")]
        found = self.findings([one("//p:a", [first, second])], 1, policy=policy("//p:a"))
        self.assertEqual(len(found), 1)

    def test_tests_and_fuzzers_are_not_graded(self):
        for kind in ("c_test", "c_fuzz"):
            fn = func("f")
            fn["side_effects"] = [fact("multiple")]
            self.assertEqual(self.rules([module("//p:t", [unit("p/t.c", [fn])], kind=kind)], 0,
                                        policy=policy("//p:t")), [], kind)

    def test_facts_without_the_key_and_with_an_empty_list_are_green(self):
        self.assertEqual(self.rules([one("//p:a", [func("f")])], 0, policy=policy("//p:a")), [])
        self.assertEqual(self.rules([with_effects("//p:a", [])], 0, policy=policy("//p:a")), [])

    def test_an_unknown_kind_is_exit_2(self):
        self.run_gate([with_effects("//p:a", [fact("sometimes")])], policy=policy("//p:a"), expect=2)
