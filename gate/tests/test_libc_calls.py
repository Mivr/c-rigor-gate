"""Check 55: a call of a function a toolchain header declares is judged like an undefined symbol, even when clang
lowers it inline and the object keeps no symbol."""

from rigor_lib import cscan
from tests import test_facts
from tests.helpers import TempDirTestCase
from tests.test_cscan import LVGL_H, ROOT, VENDOR, mark
from tests.test_facts import CTEST, GLOBAL, facts, unit

STDLIB = (mark("a.c") + mark(ROOT + "/stdlib.h", 1, " 1 3") + "extern int abs(int __x);\n"
          "static inline int helper(int v) { return abs(v); }\n" + mark("a.c", 2, " 2"))


def scan(text):
    collector = cscan.Collector((ROOT,), (), product_cell="root", product_root=".")
    collector.scan(text)
    return collector.result()


class ScanCalls(TempDirTestCase):
    def test_a_product_call_of_a_declared_function_is_a_fact(self):
        result = scan(STDLIB + "int f(int x) { return abs(x); }\n")
        self.assertEqual(result["libc_calls"], [{"name": "abs", "file": "a.c", "line": 2}])

    def test_calls_inside_toolchain_bodies_and_undeclared_names_are_not_facts(self):
        result = scan(STDLIB + "int g(int x);\nint f(int x) { return g(x); }\n")
        self.assertNotIn("libc_calls", result)

    def test_a_call_split_over_lines_and_a_keyword_call_shape(self):
        result = scan(STDLIB + "int f(int x) { return\n abs\n (x); }\n")
        self.assertEqual([c["name"] for c in result["libc_calls"]], ["abs"])
        self.assertNotIn("libc_calls", scan(STDLIB + "int f(int x) { return sizeof(x) + (x); }\n"))


class ScanVendor(TempDirTestCase):
    def test_a_function_a_vendored_library_header_declares_is_not_a_libc_call(self):
        text = (mark("a.c") + mark(LVGL_H, 1, " 1") + "extern int mbed_conf(int __x);\n" + mark("a.c", 2, " 2")
                + "int f(int x) { return mbed_conf(x); }\n")
        collector = cscan.Collector((ROOT,), [VENDOR], product_cell="root", product_root=".")
        collector.scan(text)
        self.assertNotIn("libc_calls", collector.result())


class SymbolsCalls(TempDirTestCase):
    run_gate = test_facts.FactsCase.run_gate

    def module(self):
        document = facts("//p:lib", [unit(defined=["f"])])
        document["units"][0]["libc_calls"] = [{"name": "abs", "file": "p/a.c", "line": 3}]
        return document

    def rules(self, policy):
        outcome, result = self.run_gate("symbols", [self.module(), CTEST], policy=GLOBAL + policy, expect_code=None)
        return result["status"], sorted((f["rule"], f.get("symbol")) for f in result["findings"])

    def test_a_call_with_no_symbol_and_no_allow_entry_fails(self):
        self.assertEqual(self.rules('[module."//p:lib"]\nallow = []\n'), ("FAIL", [("undeclared-symbol", "abs")]))

    def test_the_allow_entry_is_the_green_control_and_counts_as_used(self):
        self.assertEqual(self.rules('[module."//p:lib"]\nallow = ["abs"]\n'), ("PASS", []))


del test_facts
