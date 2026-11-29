"""Check 65: an automatic object is initialised where it is declared (`uninitialised-declaration`)."""

from rigor_lib import cscan
from tests import test_facts
from tests.helpers import TempDirTestCase
from tests.test_cscan import mark
from tests.test_facts import CTEST, GLOBAL, facts, unit


def scan(text):
    collector = cscan.Collector((), ())
    collector.scan(mark("a.c") + text)
    result = collector.result()
    return sorted((e["name"], e["line"]) for e in result.get("uninit", []))


class ScanUninit(TempDirTestCase):
    def test_a_struct_declared_without_an_initialiser_is_found(self):
        text = "struct reply { int a; };\nvoid fill(struct reply *);\nvoid f(void) {\n struct reply r;\n fill(&r);\n}\n"
        self.assertEqual(scan(text), [("r", 4)])

    def test_every_declarator_without_an_initialiser_is_found(self):
        self.assertEqual(scan("void f(void) {\n int a = 0, b, *p;\n unsigned char buf[8];\n}\n"),
                         [("b", 2), ("buf", 3), ("p", 2)])

    def test_initialised_declarations_are_not_found(self):
        text = ("struct reply { int a; };\nvoid f(int n) {\n struct reply r = {0};\n int a[4] = {0};\n int x = n;\n"
                " const char *s = \"q\";\n char c[] = \"x\";\n}\n")
        self.assertEqual(scan(text), [])

    def test_static_extern_typedef_prototype_and_tag_are_not_automatic_objects(self):
        text = ("void f(void) {\n static int s;\n extern int e;\n typedef int word;\n int g(int);\n struct t;\n}\n")
        self.assertEqual(scan(text), [])

    def test_a_function_pointer_without_an_initialiser_is_found(self):
        self.assertEqual(scan("void f(void) {\n int (*fp)(int);\n}\n"), [("fp", 2)])

    def test_members_of_an_aggregate_defined_inside_a_function_are_not_declarations(self):
        self.assertEqual(scan("void f(void) {\n struct t { int m; } v = {0};\n}\n"), [])
        self.assertEqual(scan("void f(void) {\n struct t { int m; } v;\n}\n"), [("v", 2)])

    def test_assignments_calls_and_parameters_are_not_declarations(self):
        self.assertEqual(scan("void g(int);\nvoid f(int n, char *q) {\n n = 2;\n g(n);\n q[0] = 0;\n}\n"), [])

    def test_text_outside_a_function_body_is_not_read(self):
        self.assertEqual(scan("int a;\nstruct s { int q; } v;\n"), [])


class SymbolsUninit(TempDirTestCase):
    run_gate = test_facts.FactsCase.run_gate

    def rules(self, names, kind="c_library"):
        module = facts("//p:widget", [unit(defined=["f"])], kind=kind)
        module["units"][0]["uninit"] = [{"name": n, "file": "p/a.c", "line": i + 3} for i, n in enumerate(names)]
        policy = GLOBAL + '[module."//p:widget"]\nallow = []\n'
        _, result = self.run_gate("symbols", [module, CTEST], policy=policy, expect_code=None)
        return sorted((f["rule"], f.get("variable")) for f in result["findings"] if f["rule"] != "unused-allow")

    def test_each_declaration_fails(self):
        self.assertEqual(self.rules(["r", "buf"]),
                         [("uninitialised-declaration", "buf"), ("uninitialised-declaration", "r")])

    def test_no_declaration_passes(self):
        self.assertEqual(self.rules([]), [])

    def test_a_test_target_is_judged_too(self):
        self.assertEqual(self.rules(["r"], kind="c_test"), [("uninitialised-declaration", "r")])


del test_facts
