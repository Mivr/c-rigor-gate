"""#320: a product `#define` (or `#undef`) of the include guard of one of the gate's own headers is `reserved-macro`.

Defined before the include, the guard skips the header's whole text (`rt/platform.h`'s asserts among it) while the
include still looks read, so `platform-asserts-missing` passed. The guards are read from the header files the gate's
libraries export (`--gate-header`, `rules/facts.bzl`), never from a list in the scanner."""

import json
import subprocess
import sys

from rigor_lib import cscan
from tests.helpers import GATE_DIR, TempDirTestCase, read_json, run_rigor
from tests.test_cscan import ROOT, buck_out, mark
from tests.test_facts import CTEST, GLOBAL, facts, unit

SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
REPO = GATE_DIR.parent
HASH = "0123456789abcdef"
# The gate's header as a product unit reads it: the exported tree of `gate//rt:require` in the gate's cell.
GATE_TREE = "buck-out/v2/gen/gate/%s/rt/__require__/buck-headers/rt/platform.h" % HASH
# The same header at its source path: how the gate's own sources include their headers (ctest.c, "ctest.h").
SOURCE = "gate/rt/platform.h"
GUARDS = {"RIGOR_RT_PLATFORM_H": {SOURCE}, "CTEST_H": {"gate/ctest/ctest.h"}}
HEADER = ("/* the asserts */\n#ifndef RIGOR_RT_PLATFORM_H\n#define RIGOR_RT_PLATFORM_H\n_Static_assert(1, \"x\");\n"
          "#endif\n")


def product_names(text, guards=GUARDS):
    collector = cscan.Collector((ROOT,), (), (), None, guards, product_cell="root", product_root=".")
    collector.scan(text)
    return sorted(i["name"] for i in collector.result()["identifiers"] if not i["gate"])


def bypass(product="a.c", header=GATE_TREE):
    """`product` defines the guard, then includes the header at `header`: the compiler enters it and skips its text."""
    return mark(product) + "#define RIGOR_RT_PLATFORM_H\n" + mark(header, 1, " 1") + mark(product, 3, " 2") + \
        "int main(void) { return 0; }\n"


class GuardOfAHeader(TempDirTestCase):
    def guard(self, text):
        path = self.tmp / "h.h"
        path.write_text(text, encoding="utf-8")
        return cscan.include_guard(str(path))

    def test_the_first_two_directives_after_comments(self):
        self.assertEqual(self.guard(HEADER), "RIGOR_RT_PLATFORM_H")
        comments = "// one\n/* #ifndef NOT_IT\n#define NOT_IT */\n  #  ifndef G_H\n# define G_H\n"
        self.assertEqual(self.guard(comments), "G_H")
        self.assertEqual(self.guard("#if !defined(G_H)\n#define G_H 1\n#endif\n"), "G_H")
        self.assertEqual(self.guard("#if ! defined G_H\n#define G_H\n#endif\n"), "G_H")
        self.assertEqual(self.guard("#ifndef \\\nG_H\n#define G_H /* guard */\n"), "G_H")

    def test_a_header_without_a_guard_stops_the_scanner(self):
        for text in ("int x;\n", "#pragma once\nint x;\n", "#ifndef G_H\n#define OTHER_H\n", "#ifndef G_H\n",
                     "#include <stdint.h>\n#ifndef G_H\n#define G_H\n", "#ifndef G_H\n#define G_H(x) x\n",
                     "#if defined(G_H)\n#define G_H\n"):
            with self.subTest(text=text):
                with self.assertRaises(SystemExit) as raised:
                    self.guard(text)
                self.assertIn("no include guard", str(raised.exception))

    def test_the_gates_own_headers_have_guards(self):
        found = {name: cscan.include_guard(str(REPO / name)) for name in
                 ("rt/platform.h", "rt/require.h", "rt/conv.h", "ctest/ctest.h", "ctest/sanlog.h", "ctest/traps.h")}
        self.assertEqual(found["rt/platform.h"], "RIGOR_RT_PLATFORM_H")
        self.assertEqual(len(set(found.values())), len(found))

    def test_the_map_keys_each_guard_to_its_headers(self):
        first, second = self.tmp / "a.h", self.tmp / "b.h"
        first.write_text(HEADER, encoding="utf-8")
        second.write_text("#ifndef B_H\n#define B_H\n#endif\n", encoding="utf-8")
        self.assertEqual(cscan.gate_guards([str(first), str(self.tmp / "." / "b.h")]),
                         {"RIGOR_RT_PLATFORM_H": {str(first)}, "B_H": {str(second)}})


class ScannerFacts(TempDirTestCase):
    def test_a_product_define_of_the_guard_is_a_fact(self):
        self.assertEqual(product_names(bypass()), ["#define RIGOR_RT_PLATFORM_H"])

    def test_an_undef_is_one_too(self):
        text = mark("a.c") + mark(GATE_TREE, 1, " 1") + "#define RIGOR_RT_PLATFORM_H\n" + mark("a.c", 2, " 2") + \
            "#undef RIGOR_RT_PLATFORM_H\n"
        self.assertEqual(product_names(text), ["#undef RIGOR_RT_PLATFORM_H"])

    def test_every_gate_header_is_covered_not_only_the_platform_one(self):
        self.assertEqual(product_names(mark("t.c") + "#define CTEST_H\n"), ["#define CTEST_H"])

    def test_the_headers_own_definition_is_not(self):
        for path in (GATE_TREE, SOURCE, "./" + SOURCE):
            with self.subTest(path=path):
                text = mark("a.c") + mark(path, 1, " 1") + "#define RIGOR_RT_PLATFORM_H\n" + mark("a.c", 2, " 2")
                self.assertEqual(product_names(text), [])

    def test_a_product_file_spelled_like_the_header_is_the_products(self):
        # a product's own `rt/platform.h` that defines the guard and nothing else: the gate's one is then skipped
        for path in ("rt/platform.h", "core/gate/rt/platform.h", "core/" + GATE_TREE):
            with self.subTest(path=path):
                self.assertEqual(product_names(bypass(header=GATE_TREE).replace(mark("a.c"), mark(path), 1)),
                                 ["#define RIGOR_RT_PLATFORM_H"])

    def test_another_gate_headers_file_does_not_make_it_own(self):
        text = mark("a.c") + mark("gate/ctest/ctest.h", 1, " 1") + "#define RIGOR_RT_PLATFORM_H\n"
        self.assertEqual(product_names(text), ["#define RIGOR_RT_PLATFORM_H"])

    def test_an_unrelated_guard_is_fine(self):
        self.assertEqual(product_names(mark("a.c") + "#define APP_H\n"), [])

    def test_without_gate_headers_nothing_is_reserved(self):
        self.assertEqual(product_names(bypass(), guards=None), [])


class EndToEnd(TempDirTestCase):
    def cscan(self, headers, text):
        pre = self.tmp / "a.i"
        pre.write_text(text, encoding="utf-8")
        nm = self.tmp / "nm"
        nm.write_text("#!/bin/sh\nprintf 'main T 0 0\\n'\n", encoding="utf-8")
        nm.chmod(0o755)
        out = buck_out(self.tmp, "facts.json")
        argv = [sys.executable, "-I", "-B", SCANNER, "--label", "//app:app", "--kind", "c_binary", "--nm", str(nm),
                "--gate-cell", "gate", "--product-cell", "root", "--product-root", ".", "--unit", "app.c.o", str(pre), str(pre), "--out", out]
        for header in headers:
            argv += ["--gate-header", header]
        done = subprocess.run(argv, capture_output=True, text=True, timeout=60, cwd=self.tmp)
        return done, (json.loads((self.tmp / out).read_text()) if done.returncode == 0 else None)

    def write(self, path, text):
        target = self.tmp / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8")
        return path

    def test_the_scanner_reads_the_guards_from_the_headers_it_is_given(self):
        header = self.write(SOURCE, HEADER)
        done, doc = self.cscan([header], bypass())
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual([(i["name"], i["file"], i["line"]) for i in doc["units"][0]["identifiers"]],
                         [("#define RIGOR_RT_PLATFORM_H", "a.c", 1)])

    def test_a_gate_header_without_a_guard_fails_the_action(self):
        done, _ = self.cscan([self.write("gate/rt/x.h", "int x;\n")], bypass())
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("no include guard", done.stderr)

    def test_the_fact_is_reserved_macro(self):
        policy = self.tmp / "policy.toml"
        policy.write_text(GLOBAL + '[module."//app:app"]\n', encoding="utf-8")
        fdir = self.sub("facts")
        for index, document in enumerate([facts("//app:app", [unit(identifiers=[("#define RIGOR_RT_PLATFORM_H", 1)])],
                                                kind="c_binary"), CTEST]):
            (fdir / ("f%d.json" % index)).write_text(json.dumps(document), encoding="utf-8")
        out = self.tmp / "out.json"
        outcome = run_rigor(["facts", "--gate", "semantic-suppressions", "--facts", fdir, "--policy", policy,
                             "--out", out])
        self.assertExit(outcome, 1)
        self.assertEqual([(f["rule"], f["name"]) for f in read_json(out)["findings"]],
                         [("reserved-macro", "#define RIGOR_RT_PLATFORM_H")])
