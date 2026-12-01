"""#325: a product `#define` (or `#undef`) of a name a toolchain or gate header declares is `reserved-macro`.

`#define uint16_t uint8_t` made `conv_size_to_u16(300, &n)` store 44 (#69's review), and `#define size_t uintptr_t`
before `rt/platform.h` changes what its asserts test; neither name is reserved, a keyword or a toolchain macro. The
toolchain's names are the ones its text in the unit declares (`cscan.FileScopeNames`, parameter names excepted); a gate
header's are every name its source text uses (`cscan.header_names`, read from the `--gate-header` file) for a macro
written before the include, and what the header still changes (`cscan.header_late_names`) for one written after it."""

import json
import subprocess
import sys

from rigor_lib import cscan
from tests.helpers import GATE_DIR, TempDirTestCase, read_json, run_rigor
from tests.test_cscan import LVGL_H, ROOT, VENDOR, buck_out, mark
from tests.test_facts import CTEST, GLOBAL, facts, unit

SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
REPO = GATE_DIR.parent
HASH = "0123456789abcdef"
STDINT = ROOT + "/stdint.h"
PLATFORM = "buck-out/v2/gen/gate/%s/rt/__require__/buck-headers/rt/platform.h" % HASH
CONV = "buck-out/v2/gen/gate/%s/rt/__conv__/buck-headers/rt/conv.h" % HASH
CTEST_H = "buck-out/v2/gen/gate/%s/ctest/__ctest__/buck-headers/ctest.h" % HASH
# The gate headers at their source paths (`--gate-header`), as `rules/facts.bzl` hands them to the scanner.
SOURCES = {"RIGOR_RT_PLATFORM_H": "gate/rt/platform.h", "RIGOR_RT_CONV_H": "gate/rt/conv.h",
           "CTEST_H": "gate/ctest/ctest.h"}
TEXTS = {guard: (REPO / path[len("gate/"):]).read_text(encoding="utf-8") for guard, path in SOURCES.items()}
GUARDS = {guard: {path} for guard, path in SOURCES.items()}
NAMES = {guard: cscan.header_names(text) for guard, text in TEXTS.items()}
LATE = {guard: cscan.header_late_names(text) for guard, text in TEXTS.items()}


def product_names(text, guards=GUARDS, names=NAMES, late=None):
    collector = cscan.Collector((ROOT,), (VENDOR,), (), None, guards, names, late, product_cell="root", product_root=".")
    collector.scan(text)
    return sorted(i["name"] for i in collector.result()["identifiers"] if not i["gate"])


def toolchain(declarations, product):
    """`a.c` includes a toolchain header holding `declarations`, then writes `product`."""
    return mark("a.c") + mark(STDINT, 1, " 1 3") + declarations + mark("a.c", 2, " 2") + product


def reads(header, guard, before="", after="", product="a.c"):
    """`product` writes `before`, includes the gate header at `header` (which defines its guard), then `after`."""
    return (mark(product) + before + mark(header, 1, " 1") + "#define %s\n" % guard + mark(product, 3, " 2") + after)


class ToolchainDeclarations(TempDirTestCase):
    def test_a_typedef_a_function_an_object_and_an_enumerator_are_refused(self):
        declarations = ("typedef unsigned short uint16_t;\n"
                        "extern void *memcpy (void *__restrict __dest, const void *__restrict __src,\n"
                        "                     unsigned long __n);\n"
                        "extern int optind;\n"
                        "enum { _SC_ARG_MAX, SC_PAGE = (1 << 2), SC_LAST };\n")
        for name in ("uint16_t", "memcpy", "optind", "SC_PAGE", "SC_LAST"):
            with self.subTest(name=name):
                self.assertEqual(product_names(toolchain(declarations, "#define %s other\n" % name)),
                                 ["#define %s" % name])

    def test_an_undef_is_refused_too(self):
        self.assertEqual(product_names(toolchain("typedef unsigned long size_t;\n", "#undef size_t\n")),
                         ["#undef size_t"])

    def test_an_unrelated_name_is_not(self):
        self.assertEqual(product_names(toolchain("typedef unsigned short uint16_t;\n", "#define APP_WIDTH 16\n")), [])

    def test_enumerators_of_a_typedef_and_of_a_nested_enum(self):
        declarations = ("typedef enum { RED, GREEN = 2 } colour_t;\n"
                        "struct holder { enum { INNER_A, INNER_B } kind; int member; };\n")
        for name in ("RED", "GREEN", "colour_t", "INNER_A", "INNER_B", "holder"):
            with self.subTest(name=name):
                self.assertEqual(product_names(toolchain(declarations, "#define %s 1\n" % name)), ["#define %s" % name])

    def test_members_and_function_bodies_are_not_declarations_of_the_header(self):
        declarations = ("struct tm { int tm_sec; int tm_min; };\n"
                        "static inline int twice(int __x) { int doubled = __x + __x; return doubled; }\n")
        for name in ("tm_sec", "tm_min", "doubled"):
            with self.subTest(name=name):
                self.assertEqual(product_names(toolchain(declarations, "#define %s 1\n" % name)), [])
        self.assertEqual(product_names(toolchain(declarations, "#define twice(x) (x)\n")), ["#define twice"])

    def test_parameter_names_are_not_declarations_of_the_header(self):
        declarations = ("extern int mpi_exp_mod(void *X, const void *A, const void *N, unsigned long);\n"
                        "void (*signal(int sig, void (*func)(int)))(int);\n"
                        "extern int (*hook)(void);\n"
                        "typedef void (*cb_t)(int code);\n"
                        "typedef int fn_t(struct holder *self);\n"
                        "static inline int twice(int value) { return value + value; }\n"
                        "extern int put(const char *__restrict text) __attribute__((format(printf, 1, 0)));\n"
                        "_Static_assert(LEFT_N == RIGHT_N, \"m\");\n")
        for name in ("mpi_exp_mod", "signal", "hook", "cb_t", "fn_t", "holder", "twice", "put", "format", "printf",
                     "LEFT_N", "RIGHT_N"):
            with self.subTest(name=name):
                self.assertEqual(product_names(toolchain(declarations, "#define %s 1\n" % name)), ["#define %s" % name])
        for name in ("X", "A", "N", "sig", "code", "self", "value", "text"):
            with self.subTest(name=name):
                self.assertEqual(product_names(toolchain(declarations, "#define %s 1\n" % name)), [])

    def test_a_gate_owned_third_party_header_counts_like_the_toolchain(self):
        text = mark("a.c") + mark(LVGL_H, 1, " 1") + "void lv_obj_clean(void *obj);\n" + mark("a.c", 2, " 2") + \
            "#define lv_obj_clean my_clean\n"
        self.assertEqual(product_names(text), ["#define lv_obj_clean"])

    def test_only_the_units_own_toolchain_text_counts(self):
        self.assertEqual(product_names(mark("a.c") + "#define memcpy my_copy\n"), [])


class GateHeaderNames(TempDirTestCase):
    def test_declarations_macros_and_the_toolchain_names_the_header_uses(self):
        text = ('/* comment: hidden_name */\n#ifndef G_H\n#define G_H\n#include <stdint.h>\n'
                '#if defined(tripped)\n#error rt renamed_in_error\n#endif\n'
                'enum g_status { G_OK = 0 };\n'
                'static inline enum g_status g_put(size_t value, uint16_t *out) { // trailing_comment\n'
                '    const char *s = "string_word"; (void)s; *out = (uint16_t)value; return G_OK; }\n'
                '#define G_CALL(arg, ...) g_put((arg), helper_name)\n#define G_MAX UINT16_MAX\n#endif\n')
        names = cscan.header_names(text)
        for name in ("G_H", "tripped", "g_status", "G_OK", "g_put", "size_t", "value", "uint16_t", "out", "s",
                     "G_CALL", "helper_name", "G_MAX", "UINT16_MAX"):
            with self.subTest(name=name):
                self.assertIn(name, names)
        for name in ("hidden_name", "stdint", "h", "include", "renamed_in_error", "string_word", "trailing_comment",
                     "arg", "ifndef", "define", "error", "endif"):
            with self.subTest(name=name):
                self.assertNotIn(name, names)

    def test_after_the_include_only_what_the_header_declares_and_its_macros_use(self):
        text = ('#ifndef G_H\n#define G_H\n#include <stdint.h>\n#if defined(tripped)\n#error rt renamed\n#endif\n'
                'enum g_status { G_OK = 0 };\ntypedef struct { int member; } g_box;\n'
                'static inline enum g_status g_put(size_t value, uint16_t *out) {\n'
                '    const char *s = "w"; (void)s; *out = (uint16_t)value; return G_OK; }\n'
                'void g_take(int (*sink)(int code), g_box *box);\n'
                '#define G_CALL(arg, ...) g_put((arg), helper_name)\n#define G_MAX UINT16_MAX\n#endif\n')
        late = cscan.header_late_names(text)
        for name in ("G_H", "g_status", "G_OK", "g_box", "g_put", "size_t", "uint16_t", "g_take", "sink", "G_CALL",
                     "helper_name", "G_MAX", "UINT16_MAX"):
            with self.subTest(name=name):
                self.assertIn(name, late)
        for name in ("tripped", "value", "out", "s", "member", "code", "box", "arg"):
            with self.subTest(name=name):
                self.assertNotIn(name, late)
        self.assertTrue(late <= cscan.header_names(text))

    def test_the_gates_own_headers(self):
        self.assertTrue({"size_t", "int32_t", "int64_t", "SIZE_MAX", "UINT32_MAX", "CHAR_BIT"}
                        <= NAMES["RIGOR_RT_PLATFORM_H"])
        self.assertTrue({"conv_status", "CONV_OK", "CONV_RANGE", "conv_size_to_u16", "value", "out", "uint16_t",
                         "UINT16_MAX", "bool"} <= NAMES["RIGOR_RT_CONV_H"])
        self.assertTrue({"ctest_check", "ctest_t", "CHECK", "CTEST_SUITE", "main", "int64_t"} <= NAMES["CTEST_H"])
        self.assertFalse({"cond", "expression", "suite_name"} & NAMES["CTEST_H"])

    def test_the_map_keys_each_guard_to_its_names(self):
        path = self.tmp / "g.h"
        path.write_text("#ifndef G_H\n#define G_H\ntypedef int g_t;\n#endif\n", encoding="utf-8")
        self.assertEqual(cscan.gate_names([str(path)]), {"G_H": {"G_H", "g_t"}})


class GateHeaderFacts(TempDirTestCase):
    def test_a_type_the_platform_asserts_test_renamed_before_the_include(self):
        text = reads(PLATFORM, "RIGOR_RT_PLATFORM_H", before="#define size_t uintptr_t\n")
        self.assertEqual(product_names(text), ["#define size_t"])

    def test_and_after_it(self):
        text = reads(PLATFORM, "RIGOR_RT_PLATFORM_H", after="#define int32_t int\n")
        self.assertEqual(product_names(text), ["#define int32_t"])

    def test_a_function_an_enumerator_and_a_parameter_of_conv(self):
        for name in ("conv_size_to_u16", "CONV_OK", "value", "uint16_t"):
            with self.subTest(name=name):
                text = reads(CONV, "RIGOR_RT_CONV_H", before="#define %s other\n" % name)
                self.assertEqual(product_names(text), ["#define %s" % name])

    def test_a_function_a_ctest_macro_uses(self):
        text = reads(CTEST_H, "CTEST_H", before="#undef ctest_check\n")
        self.assertEqual(product_names(text), ["#undef ctest_check"])

    def test_after_the_include_a_parameter_name_is_free_and_a_declared_name_is_not(self):
        for header, guard, name in ((CONV, "RIGOR_RT_CONV_H", "value"), (CONV, "RIGOR_RT_CONV_H", "out"),
                                    (CTEST_H, "CTEST_H", "n"), (CTEST_H, "CTEST_H", "alen"),
                                    (CTEST_H, "CTEST_H", "expr")):
            with self.subTest(name=name):
                define = "#define %s 2\n" % name
                self.assertEqual(product_names(reads(header, guard, after=define), late=LATE), [])
                self.assertEqual(product_names(reads(header, guard, before=define), late=LATE),
                                 ["#define %s" % name])
        for header, guard, name in ((CONV, "RIGOR_RT_CONV_H", "CONV_OK"), (CONV, "RIGOR_RT_CONV_H", "conv_size_to_u16"),
                                    (CTEST_H, "CTEST_H", "ctest_check"), (CTEST_H, "CTEST_H", "ctest_fn"),
                                    (CTEST_H, "CTEST_H", "argc"), (CTEST_H, "CTEST_H", "ctest_cases_"),
                                    (PLATFORM, "RIGOR_RT_PLATFORM_H", "int32_t")):
            with self.subTest(name=name):
                self.assertEqual(product_names(reads(header, guard, after="#define %s 2\n" % name), late=LATE),
                                 ["#define %s" % name])

    def test_a_unit_that_does_not_read_the_header_may_use_its_names(self):
        for text in (mark("a.c") + "#define value 1\n#define CHECK(x) (x)\n",
                     reads(PLATFORM, "RIGOR_RT_PLATFORM_H", after="#define value 1\n#define CHECK(x) (x)\n")):
            with self.subTest(text=text):
                self.assertEqual(product_names(text), [])

    def test_an_unrelated_name_is_not(self):
        self.assertEqual(product_names(reads(CONV, "RIGOR_RT_CONV_H", after="#define APP_WIDTH 16\n")), [])

    def test_the_headers_own_macros_are_not(self):
        own = "#define CHECK(t, cond) (ctest_check((t), (cond) ? 1 : 0, 0, 0, 0))\n"
        for path in (CTEST_H, SOURCES["CTEST_H"]):
            with self.subTest(path=path):
                text = mark("t.c") + mark(path, 1, " 1") + "#define CTEST_H\n" + own + mark("t.c", 2, " 2")
                self.assertEqual(product_names(text), [])

    def test_a_product_file_spelled_like_the_header_is_the_products(self):
        text = (mark("t.c") + mark(CTEST_H, 1, " 1") + "#define CTEST_H\n" + mark("t.c", 2, " 2") +
                mark("ctest.h", 1, " 1") + "#define CHECK(t, cond) (cond)\n" + mark("t.c", 3, " 2"))
        self.assertEqual(product_names(text), ["#define CHECK"])

    def test_another_gate_headers_file_does_not_make_it_own(self):
        text = (mark("t.c") + mark(CTEST_H, 1, " 1") + "#define CTEST_H\n" + mark("t.c", 2, " 2") +
                mark(SOURCES["RIGOR_RT_CONV_H"], 1, " 1") + "#define RIGOR_RT_CONV_H\n#define ctest_check fake\n" +
                mark("t.c", 3, " 2"))
        self.assertEqual(product_names(text), ["#define ctest_check"])

    def test_without_gate_headers_nothing_more_is_reserved(self):
        text = reads(PLATFORM, "RIGOR_RT_PLATFORM_H", before="#define size_t uintptr_t\n")
        self.assertEqual(product_names(text, guards=None, names=None), [])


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

    def test_the_scanner_reads_the_names_from_the_headers_it_is_given(self):
        header = self.tmp / SOURCES["RIGOR_RT_PLATFORM_H"]
        header.parent.mkdir(parents=True)
        header.write_text(TEXTS["RIGOR_RT_PLATFORM_H"], encoding="utf-8")
        text = reads(PLATFORM, "RIGOR_RT_PLATFORM_H", before="#define size_t uintptr_t\n")
        done, doc = self.cscan([SOURCES["RIGOR_RT_PLATFORM_H"]], text)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual([(i["name"], i["file"], i["line"]) for i in doc["units"][0]["identifiers"]],
                         [("#define size_t", "a.c", 1)])

    def test_the_scanner_frees_a_parameter_name_after_the_include_only(self):
        header = self.tmp / SOURCES["RIGOR_RT_CONV_H"]
        header.parent.mkdir(parents=True)
        header.write_text(TEXTS["RIGOR_RT_CONV_H"], encoding="utf-8")
        for where, want in (("after", []), ("before", [("#define value", "a.c", 1)])):
            with self.subTest(where=where):
                text = reads(CONV, "RIGOR_RT_CONV_H", **{where: "#define value 2\n"})
                done, doc = self.cscan([SOURCES["RIGOR_RT_CONV_H"]], text)
                self.assertEqual(done.returncode, 0, done.stderr)
                self.assertEqual([(i["name"], i["file"], i["line"]) for i in doc["units"][0]["identifiers"]], want)

    def test_the_fact_is_reserved_macro(self):
        policy = self.tmp / "policy.toml"
        policy.write_text(GLOBAL + '[module."//app:app"]\n', encoding="utf-8")
        fdir = self.sub("facts")
        names = [("#define uint16_t", 4), ("#define memcpy", 5)]
        for index, document in enumerate([facts("//app:app", [unit(identifiers=names)], kind="c_binary"), CTEST]):
            (fdir / ("f%d.json" % index)).write_text(json.dumps(document), encoding="utf-8")
        out = self.tmp / "out.json"
        outcome = run_rigor(["facts", "--gate", "semantic-suppressions", "--facts", fdir, "--policy", policy,
                             "--out", out])
        self.assertExit(outcome, 1)
        self.assertEqual(sorted((f["rule"], f["name"]) for f in read_json(out)["findings"]),
                         [("reserved-macro", "#define memcpy"), ("reserved-macro", "#define uint16_t")])
