"""Check 64: the address of an automatic object may not be returned, stored outside the function's frame, or passed to
a vendored library's registration call (`stack-address-escape`)."""

from rigor_lib import cscan
from tests import test_facts
from tests.helpers import TempDirTestCase
from tests.test_cscan import mark
from tests.test_facts import CTEST, GLOBAL, facts, unit
from tests.test_lifetime import LVGL, lvgl_dir


def scan(text):
    collector = cscan.Collector((), (), product_cell="root", product_root=".")
    collector.scan(mark("a.c") + text)
    return sorted((e["name"], e["line"]) for e in collector.result().get("escapes", []))


class ScanEscapes(TempDirTestCase):
    def test_a_local_array_stored_through_a_pointer_parameter_is_a_store(self):
        text = "struct ctx { char *buf; };\nvoid f(struct ctx *ctx) {\n char local_buf[8];\n ctx->buf = local_buf;\n}\n"
        self.assertEqual(scan(text), [("store", 4)])

    def test_returning_a_local_address_or_array_is_a_return(self):
        self.assertEqual(scan("int *f(void) {\n int x = 1;\n return &x;\n}\n"), [("return", 3)])
        self.assertEqual(scan("char *f(void) {\n char b[4];\n return b;\n}\n"), [("return", 3)])
        self.assertEqual(scan("int *f(int c, int *q) {\n int x;\n return c ? &x : q;\n}\n"), [("return", 3)])
        self.assertEqual(scan("int *f(int a) {\n return &a;\n}\n"), [("return", 2)])

    def test_an_address_travels_through_a_local_pointer_until_it_is_overwritten(self):
        self.assertEqual(scan("char *f(void) {\n char b[4];\n char *p = b;\n return p;\n}\n"), [("return", 4)])
        self.assertEqual(scan("int *f(int *q) {\n int x;\n int *p = &x;\n p = q;\n return p;\n}\n"), [])

    def test_a_store_to_a_global_or_through_a_pointer_to_pointer_is_a_store(self):
        self.assertEqual(scan("int *g;\nvoid f(void) {\n int x;\n g = &x;\n}\n"), [("store", 4)])
        self.assertEqual(scan("void f(int **out) {\n int x;\n *out = &x;\n}\n"), [("store", 3)])

    def test_the_address_as_a_call_argument_is_a_fact_named_for_the_callee(self):
        self.assertEqual(scan("void reg(int, void *);\nvoid f(void) {\n int x;\n reg(1, &x);\n}\n"), [("call reg", 4)])

    def test_storage_of_the_frame_itself_and_pointers_that_only_point_elsewhere_are_not_escapes(self):
        text = ("struct s { int a; char *p; };\nvoid f(struct s *o, int *q) {\n struct s l;\n int x;\n int *p = q;\n"
                " l.p = 0;\n x = 2;\n p = &x;\n *q = x;\n o->a = (int)sizeof(l);\n o->p = o->p;\n}\n")
        self.assertEqual(scan(text), [])
        self.assertEqual(scan("int *f(int *q) {\n int *p = q;\n return &p[1];\n}\n"), [])
        self.assertEqual(scan("int *f(int *q) {\n return &q[1];\n}\n"), [])

    def test_a_static_local_is_not_automatic(self):
        self.assertEqual(scan("int *f(void) {\n static int x;\n return &x;\n}\n"), [])

    def test_a_local_array_inside_a_call_or_subscript_is_not_a_return(self):
        text = "unsigned long n(const char *);\nunsigned long f(void) {\n char b[4];\n b[0] = 0;\n return n(b) + b[0];\n}\n"
        self.assertEqual([e for e in scan(text) if e[0] == "return"], [])

    def test_text_outside_a_function_body_is_not_read(self):
        self.assertEqual(scan("int a;\nint *p = &a;\nstruct s { int *q; } v = { &a };\n"), [])


class SymbolsEscape(TempDirTestCase):
    run_gate = test_facts.FactsCase.run_gate

    def rules(self, escapes, kind="c_library", registrations=True):
        module = facts("//p:widget", [unit(defined=["f"])], deps=[LVGL], kind=kind)
        module["units"][0]["escapes"] = [{"name": n, "file": "p/a.c", "line": i + 3} for i, n in enumerate(escapes)]
        library = facts(LVGL, [unit("lv.c.o", defined=["lv_timer_create"], undefined=["memcpy"])], kind="c_third_party")
        directory = lvgl_dir(self)
        if registrations:
            (directory / "lvgl" / "REGISTRATION_CALLS").write_text("lv_timer_create\n", encoding="utf-8")
        policy = GLOBAL + '[module."//p:widget"]\nthird_party = ["%s"]\nallow = ["memcpy"]\n' % LVGL
        _, result = self.run_gate("symbols", [module, CTEST, library], policy=policy, expect_code=None,
                                  extra=["--third-party", directory])
        return sorted((f["rule"], f.get("site"), f.get("callee")) for f in result["findings"]
                      if f["rule"] != "unused-allow")

    def test_a_return_and_a_store_fail(self):
        self.assertEqual(self.rules(["return", "store"]),
                         [("stack-address-escape", "return", ""), ("stack-address-escape", "store", "")])

    def test_a_call_fails_only_for_a_listed_registration_function(self):
        self.assertEqual(self.rules(["call lv_timer_create", "call strlen"]),
                         [("stack-address-escape", "call", "lv_timer_create")])

    def test_a_library_without_the_list_registers_nothing(self):
        self.assertEqual(self.rules(["call lv_timer_create"], registrations=False), [])

    def test_a_test_target_is_judged_too(self):
        self.assertEqual(self.rules(["return"], kind="c_test"), [("stack-address-escape", "return", "")])


del test_facts
