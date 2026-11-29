"""`plain-char-arithmetic` (T048) in `rigor structure`, on hand-made facts."""

from tests.test_structure import StructureCase, func, module, one, unit


def fact(context="comparison", line=3, file="p/a.c"):
    return {"file": file, "line": line, "context": context}


def with_chars(label, facts):
    fn = func("f")
    fn["plain_chars"] = list(facts)
    return one(label, [fn])


def policy(*labels):
    return "[global]\n" + "".join('[module."%s"]\nlevel = "L3"\n' % label for label in labels)


class PlainCharTest(StructureCase):
    def test_every_context_is_plain_char_arithmetic(self):
        for context in ("arithmetic", "comparison", "shift", "index", "conversion"):
            self.assertEqual(self.rules([with_chars("//p:a", [fact(context)])], 1, policy=policy("//p:a")),
                             ["plain-char-arithmetic"], context)

    def test_the_finding_names_module_and_place(self):
        found = self.findings([with_chars("//p:a", [fact(line=7)])], 1, policy=policy("//p:a"))
        self.assertEqual([(f["module"], f["file"], f["line"]) for f in found], [("//p:a", "p/a.c", 7)])

    def test_two_contexts_on_one_line_are_one_finding(self):
        found = self.findings([with_chars("//p:a", [fact("index"), fact("shift")])], 1, policy=policy("//p:a"))
        self.assertEqual(len(found), 1)

    def test_tests_and_fuzzers_are_not_graded(self):
        for kind in ("c_test", "c_fuzz"):
            fn = func("f")
            fn["plain_chars"] = [fact()]
            self.assertEqual(self.rules([module("//p:t", [unit("p/t.c", [fn])], kind=kind)], 0,
                                        policy=policy("//p:t")), [], kind)

    def test_facts_without_the_key_and_with_an_empty_list_are_green(self):
        self.assertEqual(self.rules([one("//p:a", [func("f")])], 0, policy=policy("//p:a")), [])
        self.assertEqual(self.rules([with_chars("//p:a", [])], 0, policy=policy("//p:a")), [])

    def test_an_unknown_context_is_exit_2(self):
        self.run_gate([with_chars("//p:a", [fact("sometimes")])], policy=policy("//p:a"), expect=2)
