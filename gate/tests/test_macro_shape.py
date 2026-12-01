"""T046: a product `#define` is a constant, an include guard or one parenthesised expression (`macro-shape`), and a
product macro is never `#undef`ined (`undef-product-macro`). Scanner side and gate side."""

import json
import unittest

from rigor_lib import cscan, semantic_table
from tests.helpers import TempDirTestCase, read_json, run_rigor
from tests.test_cscan import ROOT, mark, scan
from tests.test_facts import CTEST, GLOBAL, facts, unit

POLICY = GLOBAL + """
[module."//p:lib"]
"""

SYS = ROOT + "/sys/io.h"


def names(text):
    return sorted(i["name"] for i in scan(text)["identifiers"])


def shape(name):
    return cscan.SHAPE_FACT + name


class ShapeCase(unittest.TestCase):
    def test_constants_guards_and_single_expressions_pass(self):
        for body in ("BUF_LEN 64u", "GUARD_H", "NAME \"abc\"", "CH 'x'", "SIZE (4u * 8u)", "MIN(a, b) ((a) < (b) ? (a) : (b))",
                     "ID(x) (x)", "ATTR __attribute__((noinline))", "CALL(f, x) ((f)(x))", "VA(...) (g(__VA_ARGS__))"):
            with self.subTest(body=body):
                self.assertEqual(names(mark("a.c") + "#define " + body + "\n"), [])

    def test_bad_shapes_are_reported(self):
        for name, body in (("CAT(a, b)", "a##b"), ("STR(a)", "#a"), ("NOPAREN(a)", "f(a)"), ("TWO(a)", "(a) + (b)"),
                           ("EMPTYFN()", ""), ("BRACE(x)", "({ x; })"), ("SEMI", "x;"), ("LOOP", "while (1)"),
                           ("DEF(x)", "(defined(x))"), ("OPEN", "(1"), ("BLOCK(x)", "do { x; } while (0)"),
                           ("TOKEN", "a ## b"), ("BR", "arr[1"), ("LT", "<"), ("COMMA", ","),
                           ("PLUS_ONE", "+ 1"), ("TRAIL", "1 +"), ("PARENS", "()")):
            with self.subTest(name=name):
                text = mark("a.c") + "#define %s %s\n" % (name, body)
                self.assertEqual(names(text), [shape(name.split("(")[0])])

    def test_gate_owned_header_is_not_graded_but_a_product_ctest_dir_is(self):
        gate_file = "buck-out/v2/art/root/ctest/__ctest__/0123456789abcdef/buck-headers/ctest/ctest.h"
        marker = "/root/ctest/__ctest__/"
        found = []
        for path, name in ((gate_file, "CHECK"), ("ctest/x.h", "CAT")):
            collector = cscan.Collector((ROOT,), (), (marker,), product_cell="root", product_root=".")
            collector.scan(mark(path) + "#define %s(a, b) a##b\n" % name)
            found += [i["name"] for i in collector.result()["identifiers"] if not i["gate"]]
        self.assertEqual(found, [shape("CAT")])

    def test_one_finding_per_macro_with_the_line(self):
        text = mark("a.c") + "#define OK 1\n#define CAT(a, b) a##b\n"
        found = scan(text)["identifiers"]
        self.assertEqual([(i["name"], i["line"]) for i in found], [(shape("CAT"), 2)])

    def test_undef_of_a_product_macro(self):
        text = mark("a.c") + "#define BUF_LEN 64u\n#undef BUF_LEN\n"
        self.assertEqual(names(text), [cscan.UNDEF_PRODUCT_FACT + "BUF_LEN"])

    def test_undef_of_a_macro_the_product_did_not_define_is_not_this_rule(self):
        self.assertEqual(names(mark("a.c") + "#undef NEVER_DEFINED\n"), [])

    def test_undef_across_product_files(self):
        text = mark("a.h") + "#define BUF_LEN 64u\n" + mark("b.c") + "#undef BUF_LEN\n"
        self.assertEqual(names(text), [cscan.UNDEF_PRODUCT_FACT + "BUF_LEN"])

    def test_reserved_names_stay_reserved_macro_only(self):
        text = mark("a.c") + "#define __x(a) a##a\n#undef __x\n"
        self.assertEqual(names(text), ["#define __x", "#undef __x"])

    def test_toolchain_macros_are_not_the_product(self):
        text = mark("a.c") + mark(SYS, 1, " 1 3") + "#define CAT(a, b) a##b\n#define OUT\n" + mark("a.c", 2, " 2") + "int x;\n"
        self.assertEqual(names(text), [])

    def test_tables_agree(self):
        self.assertEqual({cscan.SHAPE_FACT, cscan.UNDEF_PRODUCT_FACT}, set(semantic_table.SHAPE_FACTS))


class GateCase(TempDirTestCase):
    def rules(self, targets, code):
        fdir = self.sub("facts")
        for index, document in enumerate(targets):
            (fdir / ("f%d.json" % index)).write_text(json.dumps(document), encoding="utf-8")
        (self.tmp / "policy.toml").write_text(POLICY, encoding="utf-8")
        out = self.tmp / "out.json"
        outcome = run_rigor(["facts", "--gate", "semantic-suppressions", "--facts", fdir,
                             "--policy", self.tmp / "policy.toml", "--out", out])
        self.assertExit(outcome, code)
        return sorted((f["rule"], f["name"]) for f in read_json(out)["findings"])

    def test_shape_facts_are_findings(self):
        got = self.rules([facts("//p:lib", [unit(identifiers=[(shape("CAT"), 1), ("#undef-product BUF_LEN", 2)])]),
                          CTEST], 1)
        self.assertEqual(got, [("macro-shape", shape("CAT")),
                               ("undef-product-macro", "#undef-product BUF_LEN")])

    def test_trusted_modules_are_not_graded(self):
        document = facts("//ctest:ctest", [unit("ctest.c.o", identifiers=[(shape("CAT"), 1)])])
        self.assertEqual(self.rules([document], 0), [])

    def test_a_file_named_like_a_trusted_package_is_graded(self):
        document = facts("//p:lib", [unit(identifiers=[(shape("CHECK"), 51)])])
        document["units"][0]["identifiers"][0]["file"] = "ctest/ctest.h"
        self.assertEqual(self.rules([document, CTEST], 1), [("macro-shape", shape("CHECK"))])

    def test_reserved_macro_is_unchanged(self):
        got = self.rules([facts("//p:lib", [unit(identifiers=[("#define __x", 1)])]), CTEST], 1)
        self.assertEqual(got, [("reserved-macro", "#define __x")])


if __name__ == "__main__":
    unittest.main()
