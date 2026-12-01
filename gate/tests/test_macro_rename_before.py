"""#332: a product macro that renames a toolchain or vendored declaration before its header is `reserved-macro`.

#325 reads the toolchain's names from its text in the preprocessed unit, where a product macro defined before the include
has already renamed them: `#define lv_obj_t my_obj_t` before `lvgl.h` made every `lv_obj_t` of LVGL `my_obj_t`, so a
file-scope `lv_obj_t *` was the stored name `my_obj_t` and `third-party-pointer-stored` did not fire; `#define N *NN`
before `mbedtls/bignum.h` changed a parameter's type (that body is already `macro-shape`, #46; `#define N NN` is a
constant-shaped rename). Two rules close it, both in `Collector.macro_facts`:

* a product `#define`/`#undef` of a name with a reserved prefix of a vendored library (`third_party/RESERVED_PREFIXES`,
  handed to the scanner by `rules/facts.bzl`, and the upper-case spelling of each), whatever the order;
* a product `#define` still defined when a toolchain or vendored header is entered whose own source text uses its name
  (`cscan.EnteredHeaders`: the file at the path the line marker names, an input of the facts action)."""

import json
import re
import subprocess
import sys

from rigor_lib import cscan
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_cscan import VENDOR, buck_out, mark

SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
REPO = GATE_DIR.parent
HASH = "0123456789abcdef"
ROOT = "buck-out/v2/art/toolchains/%s/__sysroot__/tree/usr/include" % HASH
STRING_H = ROOT + "/string.h"
STDINT_H = ROOT + "/stdint.h"
LVGL_H = "buck-out/v2/art/gate/third_party/lvgl/__lvgl_headers__/%s/buck-headers/lvgl.h" % HASH
BIGNUM_H = "buck-out/v2/art/gate/third_party/mbedtls/__mbedtls_headers__/%s/buck-headers/mbedtls/bignum.h" % HASH
CTEST_H = "buck-out/v2/gen/gate/%s/ctest/__ctest__/buck-headers/ctest.h" % HASH
PREFIXES = ("LV_", "MBEDTLS_", "PSA_", "lv_", "mbedtls_", "psa_")
# The headers' own files, as the action has them; the preprocessed text below is what a product macro made of them.
SOURCES = {
    STRING_H: "extern void *memcpy (void *__restrict __dest, const void *__restrict __src, unsigned long __n);\n",
    STDINT_H: "typedef unsigned short uint16_t;\n",
    LVGL_H: "#ifndef LVGL_H\n#define LVGL_H\ntypedef struct _lv_obj_t lv_obj_t;\nvoid lv_obj_clean(lv_obj_t *obj);\n"
            "#endif\n",
    BIGNUM_H: "typedef struct mbedtls_mpi { int s; } mbedtls_mpi;\n"
              "int mbedtls_mpi_exp_mod(mbedtls_mpi *X, const mbedtls_mpi *A, const mbedtls_mpi *E,\n"
              "                        const mbedtls_mpi *N, mbedtls_mpi *prec_RR);\n",
}


class Case(TempDirTestCase):
    def setUp(self):
        super().setUp()
        for path, text in SOURCES.items():
            (self.tmp / path).parent.mkdir(parents=True, exist_ok=True)
            (self.tmp / path).write_text(text, encoding="utf-8")

    def at(self, path):
        return str(self.tmp / path)

    def collector(self, prefixes=(), headers=True):
        return cscan.Collector((self.at(ROOT),), (VENDOR,), (), cscan.OutputRoot(base=str(self.tmp)),
                               prefixes=prefixes, headers=cscan.EnteredHeaders() if headers else None, product_cell="root", product_root=".")

    def names(self, text, prefixes=(), headers=True):
        collector = self.collector(prefixes, headers)
        collector.scan(text)
        return sorted(i["name"] for i in collector.result()["identifiers"] if not i["gate"])

    def enter(self, header, text, back=2, product="a.c"):
        """`product` includes `header`, whose text in the unit is `text`, and goes on at line `back`."""
        return mark(self.at(header), 1, " 1") + text + mark(product, back, " 2")


class RenamedBeforeTheInclude(Case):
    def test_a_vendored_typedef_renamed_so_no_stored_name_is_the_librarys(self):
        text = (mark("a.c") + "#define lv_obj_t my_obj_t\n"
                + self.enter(LVGL_H, "typedef struct _lv_obj_t my_obj_t;\nvoid lv_obj_clean(my_obj_t *obj);\n", 3)
                + "static my_obj_t *g_button;\n")
        collector = self.collector()
        collector.scan(text)
        result = collector.result()
        self.assertEqual([s["name"] for s in result["stored"]], ["object my_obj_t"])
        self.assertEqual([i["name"] for i in result["identifiers"]], ["#define lv_obj_t"])

    def test_a_vendored_typedef_function_and_parameter(self):
        for header, define, renamed in (
                (LVGL_H, "#define lv_obj_t my_obj_t\n", "typedef struct _lv_obj_t my_obj_t;\n"),
                (LVGL_H, "#define lv_obj_clean my_clean\n", "void my_clean(lv_obj_t *obj);\n"),
                (BIGNUM_H, "#define N *NN\n", "int mbedtls_mpi_exp_mod(mbedtls_mpi *X, const mbedtls_mpi **NN);\n"),
                (BIGNUM_H, "#define N NN\n", "int mbedtls_mpi_exp_mod(mbedtls_mpi *X, const mbedtls_mpi *NN);\n"),
                (BIGNUM_H, "#define X Y\n", "int mbedtls_mpi_exp_mod(mbedtls_mpi *Y);\n")):
            with self.subTest(define=define):
                text = mark("a.c") + define + self.enter(header, renamed, 3)
                self.assertEqual(self.names(text), ["#define " + define.split()[1]])

    def test_a_toolchain_function_renamed_in_a_product_header(self):
        text = (mark("a.c") + mark("app/names.h", 1, " 1") + "#define memcpy my_copy\n" + mark("a.c", 2, " 2")
                + self.enter(STRING_H, "extern void *my_copy (void *__restrict __dest);\n", 3))
        self.assertEqual(self.names(text), ["#define memcpy"])

    def test_a_function_like_macro_too(self):
        text = (mark("a.c") + "#define memcpy(d, s, n) my_copy(d, s, n)\n"
                + self.enter(STRING_H, "extern void *my_copy (void *__restrict __dest);\n", 3))
        self.assertEqual(self.names(text), ["#define memcpy"])

    def test_a_header_entered_from_another_toolchain_header(self):
        text = (mark("a.c") + "#define uint16_t short\n" + mark(self.at(ROOT + "/stdlib.h"), 1, " 1")
                + self.enter(STDINT_H, "typedef unsigned short short;\n", 2, self.at(ROOT + "/stdlib.h"))
                + mark("a.c", 3, " 2"))
        (self.tmp / ROOT / "stdlib.h").write_text("#include <stdint.h>\n", encoding="utf-8")
        self.assertEqual(self.names(text), ["#define uint16_t"])

    def test_an_unrelated_name_is_not(self):
        text = (mark("a.c") + "#define APP_WIDTH 16\n#define APP_H\n"
                + self.enter(STRING_H, SOURCES[STRING_H], 3) + self.enter(LVGL_H, SOURCES[LVGL_H], 4)
                + self.enter(BIGNUM_H, SOURCES[BIGNUM_H], 5))
        self.assertEqual(self.names(text, PREFIXES), [])

    def test_a_macro_undefined_before_the_include_is_not(self):
        text = mark("a.c") + "#define N 4\n#undef N\n" + self.enter(BIGNUM_H, SOURCES[BIGNUM_H], 4)
        self.assertNotIn("#define N", self.names(text))

    def test_a_macro_defined_after_the_include_changes_no_parameter(self):
        text = mark("a.c") + self.enter(BIGNUM_H, SOURCES[BIGNUM_H], 2) + "#define N 4\n"
        self.assertEqual(self.names(text), [])

    def test_the_gates_own_text_may(self):
        text = (mark("t.c") + mark(CTEST_H, 1, " 1") + "#define N 4\n" + mark("t.c", 2, " 2")
                + self.enter(BIGNUM_H, SOURCES[BIGNUM_H], 3, "t.c"))
        self.assertEqual(self.names(text), [])

    def test_without_the_reader_nothing_more_is_reserved(self):
        text = mark("a.c") + "#define N NN\n" + self.enter(BIGNUM_H, "int f(const mbedtls_mpi *NN);\n", 3)
        self.assertEqual(self.names(text, headers=False), [])


class HeaderFiles(Case):
    def test_each_file_is_read_once_and_only_when_a_product_macro_is_defined(self):
        missing = ROOT + "/missing.h"
        quiet = mark("a.c") + self.enter(missing, "int f(void);\n") + "#define LATER 1\n"
        self.assertEqual(self.names(quiet), [])
        with self.assertRaises(SystemExit) as raised:
            self.names(mark("a.c") + "#define EARLY 1\n" + self.enter(missing, "int f(void);\n", 3))
        self.assertIn("missing.h", str(raised.exception))
        headers = cscan.EnteredHeaders()
        self.assertIn("memcpy", headers.names(self.at(STRING_H)))
        (self.tmp / STRING_H).write_text("int other;\n", encoding="utf-8")
        self.assertIn("memcpy", headers.names(self.at(STRING_H)))

    def test_the_names_are_header_names(self):
        self.assertEqual(cscan.EnteredHeaders().names(self.at(BIGNUM_H)), cscan.header_names(SOURCES[BIGNUM_H]))


class ReservedPrefixes(Case):
    def test_a_prefixed_name_in_either_order(self):
        for text in (mark("a.c") + "#define LV_COLOR_DEPTH 16\n",
                     mark("a.c") + self.enter(LVGL_H, SOURCES[LVGL_H], 2) + "#define LV_COLOR_DEPTH 16\n"):
            with self.subTest(text=text):
                self.assertEqual(self.names(text, PREFIXES, headers=False), ["#define LV_COLOR_DEPTH"])

    def test_every_prefix_and_an_undef(self):
        for line, fact in (("#undef MBEDTLS_SSL_SRV_C\n", "#undef MBEDTLS_SSL_SRV_C"),
                           ("#define psa_crypto_init my_init\n", "#define psa_crypto_init"),
                           ("#define PSA_WANT_ALG_SHA_256 1\n", "#define PSA_WANT_ALG_SHA_256"),
                           ("#define mbedtls_free(p) (p)\n", "#define mbedtls_free"),
                           ("#define lv_obj_t my_obj_t\n", "#define lv_obj_t")):
            with self.subTest(line=line):
                self.assertEqual(self.names(mark("a.c") + line, PREFIXES, headers=False), [fact])

    def test_a_name_that_only_contains_a_prefix_is_not(self):
        for name in ("APP_LV_WIDTH", "my_lv_obj", "LVX", "PSA", "mbedtls"):
            with self.subTest(name=name):
                self.assertEqual(self.names(mark("a.c") + "#define %s 1\n" % name, PREFIXES, headers=False), [])

    def test_the_gates_own_text_may(self):
        text = mark("t.c") + mark(CTEST_H, 1, " 1") + "#define LV_GATE 1\n" + mark("t.c", 2, " 2")
        self.assertEqual(self.names(text, PREFIXES, headers=False), [])

    def test_the_list_and_its_upper_case_spellings(self):
        path = self.tmp / "RESERVED_PREFIXES"
        path.write_text("mbedtls_\npsa_\nLV_\nlv_\n", encoding="utf-8")
        self.assertEqual(cscan.read_prefixes(str(path)), ("LV_", "MBEDTLS_", "PSA_", "lv_", "mbedtls_", "psa_"))
        for bad in ("mbedtls\n", "_x_\n", "lv_ \n", "\n"):
            with self.subTest(bad=bad):
                path.write_text(bad, encoding="utf-8")
                with self.assertRaises(SystemExit):
                    cscan.read_prefixes(str(path))

    def test_the_gates_list_reaches_the_scanner_from_the_build(self):
        prefixes = cscan.read_prefixes(str(REPO / "third_party" / "RESERVED_PREFIXES"))
        self.assertTrue({"MBEDTLS_", "PSA_", "mbedtls_", "psa_", "lv_", "LV_"} <= set(prefixes))
        rules = (REPO / "rules" / "facts.bzl").read_text(encoding="utf-8")
        self.assertIn('"_reserved_prefixes": attrs.source(default = "gate//third_party:RESERVED_PREFIXES")', rules)
        self.assertIn('cmd.add("--reserved-prefixes", ctx.attrs._reserved_prefixes)', rules)
        self.assertIn('export_file(name = "RESERVED_PREFIXES"', (REPO / "third_party" / "BUCK").read_text())
        source = (GATE_DIR / "rigor_lib" / "cscan.py").read_text(encoding="utf-8")
        for prefix in prefixes:
            with self.subTest(prefix=prefix):
                self.assertIsNone(re.search(r"[\"']%s[\"']" % prefix, source))


class EndToEnd(Case):
    def cscan(self, text, prefixes=True):
        pre = self.tmp / "a.i"
        pre.write_text(text, encoding="utf-8")
        nm = self.tmp / "nm"
        nm.write_text("#!/bin/sh\nprintf 'main T 0 0\\n'\n", encoding="utf-8")
        nm.chmod(0o755)
        out = buck_out(self.tmp, "facts.json")
        argv = [sys.executable, "-I", "-B", SCANNER, "--label", "//app:app", "--kind", "c_binary", "--nm", str(nm),
                "--system-root", ROOT, "--vendor-marker", VENDOR, "--gate-cell", "gate", "--product-cell", "root", "--product-root", ".",
                "--unit", "app.c.o", str(pre), str(pre), "--out", out]
        if prefixes:
            argv += ["--reserved-prefixes", str(REPO / "third_party" / "RESERVED_PREFIXES")]
        done = subprocess.run(argv, capture_output=True, text=True, timeout=60, cwd=self.tmp)
        return done, (json.loads((self.tmp / out).read_text()) if done.returncode == 0 else None)

    def facts(self, text, prefixes=True):
        done, doc = self.cscan(text, prefixes)
        self.assertEqual(done.returncode, 0, done.stderr)
        return [(i["name"], i["file"], i["line"]) for i in doc["units"][0]["identifiers"]]

    def test_the_scanner_reads_the_header_at_the_path_of_its_marker(self):
        text = (mark("a.c") + "#define N NN\n" + mark(BIGNUM_H, 1, " 1")
                + "int mbedtls_mpi_exp_mod(const mbedtls_mpi *NN);\n" + mark("a.c", 2, " 2"))
        self.assertEqual(self.facts(text), [("#define N", "a.c", 1)])

    def test_and_the_prefixes_from_the_file_it_is_given(self):
        text = mark("a.c") + "#define MBEDTLS_SSL_SRV_C\n"
        self.assertEqual(self.facts(text), [("#define MBEDTLS_SSL_SRV_C", "a.c", 1)])
        self.assertEqual(self.facts(text, prefixes=False), [])

    def test_a_header_that_is_no_input_fails_the_action(self):
        text = mark("a.c") + "#define APP_H\n" + mark(ROOT + "/absent.h", 1, " 1") + "int f(void);\n"
        done, _ = self.cscan(text)
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("absent.h", done.stderr)
