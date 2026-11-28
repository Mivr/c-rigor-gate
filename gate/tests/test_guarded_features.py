"""T045: language extensions (`register`, `restrict`, `_Noreturn`, `[static N]`, `typeof`, `__auto_type`, and the
attributes `packed`, `aligned`, `cleanup`, `noreturn`) are `guarded-feature` unless the module's policy lists them
in `allow_extensions`. Scanner side and gate side, and that the two tables agree."""

import json
import unittest

from rigor_lib import cscan, facts_policy, semantic_table
from rigor_lib.errors import InternalError
from tests.helpers import TempDirTestCase, read_json, run_rigor
from tests.test_cscan import ROOT, mark, scan
from tests.test_facts import CTEST, GLOBAL, facts, unit

POLICY = GLOBAL + """
[module."//p:lib"]
[module."//p:port"]
allow_extensions = ["aligned", "packed", "restrict"]
"""

SYS = ROOT + "/sys/io.h"


def names(text):
    return sorted({i["name"] for i in scan(text)["identifiers"]})


class ScannerCase(unittest.TestCase):
    def test_keywords_are_reported_in_product_text(self):
        text = mark("a.c") + ("void f(int *restrict p, int *__restrict q, int *__restrict__ r) { register int i = 0;"
                              " __typeof__(i) j; typeof(j) k; __typeof(k) l; __auto_type m = l; }\n"
                              "_Noreturn void g(void);\n")
        self.assertEqual(names(text), sorted(["restrict", "__restrict", "__restrict__", "register", "__typeof__",
                                              "typeof", "__typeof", "__auto_type", "_Noreturn"]))

    def test_static_array_parameter(self):
        text = mark("a.c") + "int f(int a[static 4]);\nint g(int b[ static 2], int c[\nstatic 3]);\n"
        got = [(i["name"], i["line"]) for i in scan(text)["identifiers"] if i["name"] == "[static"]
        self.assertEqual(got, [("[static", 1), ("[static", 2), ("[static", 3)])

    def test_static_elsewhere_is_not_a_static_array(self):
        text = mark("a.c") + "static int a[4];\nstatic int f(int b[4]) { static int c[2]; return b[0] + c[0]; }\n"
        self.assertEqual(names(text), [])

    def test_toolchain_text_is_not_the_product(self):
        body = "int copy(char *restrict d, const char *restrict s);\nregister int r;\n"
        text = mark("a.c") + mark(SYS, 1, " 1 3") + body + mark("a.c", 2, " 2") + "int x;\n"
        self.assertEqual(names(text), [])

    def test_attributes_are_reported(self):
        text = mark("a.c") + "struct __attribute__((packed, __aligned__(8))) s { char c; };\n"
        got = sorted(a["name"] for a in scan(text)["attributes"])
        self.assertTrue({"packed", "__aligned__"} <= set(got))

    def test_tables_agree(self):
        reported = set(cscan.EXTENSION_KEYWORDS) | {cscan.STATIC_BRACKET}
        self.assertEqual(reported, set(semantic_table.GUARDED_KEYWORDS))
        self.assertTrue(set(semantic_table.GUARDED_KEYWORDS.values()) <= set(semantic_table.GUARDED_EXTENSIONS))
        self.assertTrue(set(semantic_table.GUARDED_ATTRIBUTES) <= set(semantic_table.GUARDED_EXTENSIONS))
        self.assertFalse(set(semantic_table.GUARDED_ATTRIBUTES) & set(semantic_table.FORBIDDEN_ATTRIBUTES))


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

    def test_every_keyword_is_guarded(self):
        for name in semantic_table.GUARDED_KEYWORDS:
            with self.subTest(name=name):
                got = self.rules([facts("//p:lib", [unit(identifiers=[(name, 3)])]), CTEST], 1)
                self.assertEqual(got, [("guarded-feature", name)])
                self.setUp()

    def test_every_attribute_is_guarded_after_normalising(self):
        for name in ("packed", "__packed__", "aligned", "__aligned__", "cleanup", "__cleanup__", "noreturn",
                     "__noreturn__"):
            with self.subTest(name=name):
                got = self.rules([facts("//p:lib", [unit(attributes=[(name, 3)])]), CTEST], 1)
                self.assertEqual(got, [("guarded-feature", semantic_table.normalise_attribute(name))])
                self.setUp()

    def test_unlisted_module_and_unknown_label_fail(self):
        got = self.rules([facts("//nowhere:x", [unit(identifiers=[("register", 1)])]), CTEST], 1)
        self.assertEqual(got, [("guarded-feature", "register")])

    def test_listed_module_passes_what_it_lists_only(self):
        ok = unit(attributes=[("aligned", 1), ("__packed__", 2)], identifiers=[("__restrict", 3), ("restrict", 4)])
        self.assertEqual(self.rules([facts("//p:port", [ok]), CTEST], 0), [])
        self.setUp()
        bad = unit(attributes=[("cleanup", 1)], identifiers=[("register", 2), ("[static", 3), ("_Noreturn", 4)])
        got = self.rules([facts("//p:port", [bad]), CTEST], 1)
        self.assertEqual(got, [("guarded-feature", "[static"), ("guarded-feature", "_Noreturn"),
                               ("guarded-feature", "cleanup"), ("guarded-feature", "register")])

    def test_gate_owned_files_are_not_graded(self):
        document = facts("//p:lib", [unit(identifiers=[("_Noreturn", 3)])])
        document["units"][0]["identifiers"][0]["gate"] = True
        self.assertEqual(self.rules([document, CTEST], 0), [])

    def test_trusted_modules_are_not_graded(self):
        ok = unit("ctest.c.o", attributes=[("noreturn", 1)], identifiers=[("_Noreturn", 2)])
        self.assertEqual(self.rules([facts("//ctest:ctest", [ok])], 0), [])

    def test_test_and_fuzz_targets_are_not_graded(self):
        for kind in ("c_test", "c_fuzz"):
            with self.subTest(kind=kind):
                doc = facts("//p:t", [unit(attributes=[("packed", 1)], identifiers=[("_Noreturn", 2)])], kind=kind)
                self.assertEqual(self.rules([doc, CTEST], 0), [])
                self.setUp()
        doc = facts("//p:b", [unit(identifiers=[("_Noreturn", 2)])], kind="c_binary")
        self.assertEqual(self.rules([doc, CTEST], 1), [("guarded-feature", "_Noreturn")])

    def test_policy_names_are_checked(self):
        path = self.tmp / "bad.toml"
        path.write_text(GLOBAL + '[module."//p:x"]\nallow_extensions = ["asm"]\n', encoding="utf-8")
        with self.assertRaises(InternalError):
            facts_policy.load_policy(path)
        path.write_text(GLOBAL + '[module."//p:x"]\nallow_extensions = ["aligned", "aligned"]\n', encoding="utf-8")
        with self.assertRaises(InternalError):
            facts_policy.load_policy(path)
        path.write_text(GLOBAL + '[module."//p:x"]\nallow_extensions = ["typeof"]\n', encoding="utf-8")
        self.assertEqual(facts_policy.load_policy(path).modules["//p:x"].allow_extensions, frozenset({"typeof"}))


if __name__ == "__main__":
    unittest.main()
