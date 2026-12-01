"""#340: a product macro that renames a name a toolchain or vendored header builds by token pasting is `reserved-macro`.

#332 reads the names a header's own file spells. glibc builds `sinf` with `__MATH_PRECNAME(sin, f)` and mbedTLS builds
`private_s` with `MBEDTLS_PRIVATE(s)`: neither file spells the name, and a product macro defined before the include
renames it in the preprocessed unit. Each unit is preprocessed a second time with the product's macros inert
(`facts_inert.py`, a step of `rules/facts.bzl`), and `Collector.produces` compares what each toolchain or vendored file
spells in both runs. Scanner cases use hand-written text; the second run itself runs the installed clang on small header
trees laid out as the facts action has them, and on the host's own `<math.h>` where it builds `sinf` by pasting."""

import json
import os
import subprocess
import sys
import unittest

from rigor_lib import cscan, facts_inert
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_cscan import VENDOR, buck_out, mark
from tests.test_directive_lexer import CLANG

SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
INERT = str(GATE_DIR / "rigor_lib" / "facts_inert.py")
REPO = GATE_DIR.parent
HASH = "0123456789abcdef"
ROOT = "buck-out/v2/art/toolchains/%s/__sysroot__/tree/usr/include" % HASH
MATH_H = ROOT + "/math.h"
CALLS_H = ROOT + "/bits/mathcalls.h"
TLS = "buck-out/v2/art/gate/third_party/mbedtls/__mbedtls_headers__/%s/buck-headers" % HASH
ACCESS_H = TLS + "/mbedtls/private_access.h"
BIGNUM_H = TLS + "/mbedtls/bignum.h"
CTEST_H = "buck-out/v2/gen/gate/%s/ctest/__ctest__/buck-headers/ctest.h" % HASH
# The constructs of glibc's <math.h> and mbedTLS 3.x's private_access.h, laid out as the facts action has them.
SOURCES = {
    MATH_H: "#ifndef _MATH_H\n#define _MATH_H 1\n#define __MATH_PRECNAME(name, r) name##f##r\n"
            "#define __MATHCALL(function, suffix, args) extern float __MATH_PRECNAME(function, suffix) args;\n"
            "#if APP_LEVEL_SEEN >= 2\nextern int __math_level_two;\n#endif\n#ifdef APP_FEATURE\nextern int __math_feature;\n"
            "#endif\n#include <bits/mathcalls.h>\n#endif\n",
    CALLS_H: "__MATHCALL (sin,, (float __x))\n__MATHCALL (cos,, (float __x))\n",
    ACCESS_H: "#ifndef MBEDTLS_PRIVATE_ACCESS_H\n#define MBEDTLS_PRIVATE_ACCESS_H\n"
              "#define MBEDTLS_PRIVATE(member) private_##member\n#endif\n",
    BIGNUM_H: "#ifndef MBEDTLS_BIGNUM_H\n#define MBEDTLS_BIGNUM_H\n#include \"mbedtls/private_access.h\"\n"
              "typedef struct mbedtls_mpi {\n    signed short MBEDTLS_PRIVATE(s);\n    unsigned short MBEDTLS_PRIVATE(n);\n"
              "} mbedtls_mpi;\n#endif\n",
}


class Case(TempDirTestCase):
    def setUp(self):
        super().setUp()
        for path, text in SOURCES.items():
            (self.tmp / path).parent.mkdir(parents=True, exist_ok=True)
            (self.tmp / path).write_text(text, encoding="utf-8")

    def at(self, path):
        return str(self.tmp / path)

    def names(self, text, inert):
        collector = cscan.Collector((self.at(ROOT),), (VENDOR,), (), cscan.OutputRoot(base=str(self.tmp)),
                                    headers=cscan.EnteredHeaders(), inert=inert, product_cell="root", product_root=".")
        collector.scan(text)
        return sorted(i["name"] for i in collector.result()["identifiers"] if not i["gate"])

    def enter(self, header, text, back=2, product="a.c"):
        return mark(self.at(header), 1, " 1") + text + mark(product, back, " 2")


class PastedNames(Case):
    def test_a_math_function_glibc_builds_by_pasting(self):
        text = mark("a.c") + "#define sinf my_sinf\n" + self.enter(
            CALLS_H, "extern float my_sinf (float __x);\nextern float cosf (float __x);\n", 3)
        inert = {self.at(CALLS_H): {"extern", "float", "sinf", "cosf", "__x"}}
        self.assertEqual(self.names(text, inert), ["#define sinf"])
        self.assertEqual(self.names(text, None), [])

    def test_an_mbedtls_private_member(self):
        text = mark("a.c") + "#define private_s s\n" + self.enter(
            BIGNUM_H, "typedef struct mbedtls_mpi {\n signed short s;\n unsigned short private_n;\n} mbedtls_mpi;\n", 3)
        inert = {self.at(BIGNUM_H): {"typedef", "struct", "mbedtls_mpi", "signed", "short", "private_s", "unsigned",
                                     "private_n"}}
        self.assertEqual(self.names(text, inert), ["#define private_s"])
        self.assertEqual(self.names(text, None), [])

    def test_an_unrelated_name_is_not(self):
        text = mark("a.c") + "#define private_count app_count\n#define APP_ALIAS other\n" + self.enter(
            BIGNUM_H, "typedef struct mbedtls_mpi {\n signed short private_s;\n} mbedtls_mpi;\n", 4)
        inert = {self.at(BIGNUM_H): {"typedef", "struct", "mbedtls_mpi", "signed", "short", "private_s"}}
        self.assertEqual(self.names(text, inert), [])

    def test_a_name_both_runs_spell_is_not(self):
        member = "typedef struct mbedtls_mpi {\n signed short private_s;\n} mbedtls_mpi;\n"
        text = mark("a.c") + "#define private_s(x) (x)\n" + self.enter(BIGNUM_H, member, 3)
        inert = {self.at(BIGNUM_H): {"typedef", "struct", "mbedtls_mpi", "signed", "short", "private_s"}}
        self.assertEqual(self.names(text, inert), [])

    def test_only_while_the_macro_is_defined(self):
        inert = {self.at(CALLS_H): {"extern", "float", "sinf", "__x"}}
        renamed = self.enter(CALLS_H, "extern float my_sinf (float __x);\n", 4)
        self.assertNotIn("#define sinf", self.names(mark("a.c") + "#define sinf my_sinf\n#undef sinf\n" + renamed, inert))
        member = "typedef struct mbedtls_mpi {\n signed short private_s;\n} mbedtls_mpi;\n"
        after = mark("a.c") + self.enter(BIGNUM_H, member, 2) + "#define private_s s\n"
        self.assertEqual(self.names(after, {self.at(BIGNUM_H): {"private_s"}}), [])

    def test_only_for_the_header_that_produces_it(self):
        text = mark("a.c") + "#define sinf my_sinf\n" + self.enter(BIGNUM_H, "typedef int mbedtls_mpi;\n", 3)
        inert = {self.at(BIGNUM_H): {"typedef", "int", "mbedtls_mpi"}, self.at(CALLS_H): {"sinf"}}
        self.assertEqual(self.names(text, inert), [])

    def test_the_gates_own_text_may(self):
        text = (mark("t.c") + mark(CTEST_H, 1, " 1") + "#define sinf my_sinf\n" + mark("t.c", 2, " 2")
                + self.enter(CALLS_H, "extern float my_sinf (float __x);\n", 3, "t.c"))
        self.assertEqual(self.names(text, {self.at(CALLS_H): {"extern", "float", "sinf", "__x"}}), [])

    def test_what_a_run_spells_is_its_toolchain_and_vendored_text(self):
        collector = cscan.Collector((self.at(ROOT),), (VENDOR,), (), cscan.OutputRoot(base=str(self.tmp)), product_cell="root", product_root=".")
        collector.scan(mark("a.c") + "int product_name;\n" + self.enter(
            CALLS_H, "#define __in_a_define 1\n#pragma once_pragma_name\nextern float sinf (float __x);\n", 2))
        self.assertEqual(collector.spelled, {self.at(CALLS_H): {"extern", "float", "sinf", "__x"}})


class InertNames(unittest.TestCase):
    def test_a_body_that_can_make_a_name(self):
        for rest, can in ((" my_sinf", True), (" s", True), ("", True), ("(x) my_sinf(x)", True), ("(x)", True),
                          (" (x + 1)", True), (" 200809L", False), (' "cfg.h"', False), (" (64U * 1024U)", False),
                          ("(x) 4", False), (" -1", False)):
            with self.subTest(rest=rest):
                self.assertEqual(facts_inert.renaming(cscan, rest), can)

    def test_only_the_products_own_defines(self):
        collector = cscan.Collector(("sys",), (), product_cell="root", product_root=".")
        collector.scan(mark("a.c") + "#define B b_name\n#define A 1\n#define C\n#undef B\n" + mark("g.c", 1, " 1")
                       + mark("sys/h.h", 1, " 1") + "#define TOOLCHAIN t\n" + mark("g.c", 2, " 2"))
        self.assertEqual(facts_inert.product_names(cscan, collector), ["B", "C"])

    def test_each_name_is_saved_made_itself_and_restored(self):
        text = facts_inert.wrapped("int x;", ["A", "B"])
        self.assertTrue(text.startswith('#pragma push_macro("A")\n#ifdef A\n#undef A\n#define A A\n#endif\n'))
        self.assertTrue(text.endswith('int x;\n#pragma pop_macro("B")\n#pragma pop_macro("A")\n'))


class Runs(Case):
    """The unit preprocessed by the installed clang (`command`), then `facts_inert.py` and `cscan.py` as the facts action
    runs them."""
    command = ()

    def preprocess(self, source):
        (self.tmp / "a.c").write_text(source, encoding="utf-8")
        command = [CLANG, "-std=c17"] + list(self.command) + ["-c", "a.c"]
        done = subprocess.run(command + ["-E", "-dD", "-o", "a.i"], capture_output=True, text=True, cwd=self.tmp)
        self.assertEqual(done.returncode, 0, done.stderr)
        return command

    def inert(self, command, roots=(ROOT,)):
        out = buck_out(self.tmp, "inert/a.c.o.i")
        argv = [sys.executable, "-I", "-B", INERT, "--cscan", SCANNER, "--vendor-marker", VENDOR,
                "--product-cell", "root", "--product-root", ".", "--preprocessed", "a.i", "--out", out]
        for root in roots:
            argv += ["--system-root", root]
        done = subprocess.run(argv + ["--"] + command, capture_output=True, text=True, timeout=60, cwd=self.tmp)
        return done, out

    def facts(self, source, roots=(ROOT,), inert=True):
        done, out = self.inert(self.preprocess(source), roots)
        self.assertEqual(done.returncode, 0, done.stderr)
        nm = self.tmp / "nm"
        nm.write_text("#!/bin/sh\nprintf 'main T 0 0\\n'\n", encoding="utf-8")
        nm.chmod(0o755)
        facts = buck_out(self.tmp, "facts.json")
        argv = [sys.executable, "-I", "-B", SCANNER, "--label", "//app:app", "--kind", "c_binary", "--nm", str(nm),
                "--vendor-marker", VENDOR, "--gate-cell", "gate", "--product-cell", "root", "--product-root", ".", "--unit", "a.c.o", "a.i", "a.i", "--out", facts]
        for root in roots:
            argv += ["--system-root", root]
        if inert:
            argv += ["--inert", "a.c.o", out]
        done = subprocess.run(argv, capture_output=True, text=True, timeout=60, cwd=self.tmp)
        self.assertEqual(done.returncode, 0, done.stderr)
        units = json.loads((self.tmp / facts).read_text())["units"]
        return sorted(i["name"] for i in units[0]["identifiers"])


@unittest.skipIf(CLANG is None, "no clang installed")
class SecondRun(Runs):
    command = ("-nostdinc", "-isystem", ROOT, "-I", TLS, "-Wall", "-Wextra", "-Wpedantic", "-Werror",
               "-Wno-unused-command-line-argument")

    def test_the_mbedtls_private_member(self):
        source = '#define private_s s\n#include "mbedtls/bignum.h"\nint f(const mbedtls_mpi *x);\n'
        self.assertEqual(self.facts(source), ["#define private_s"])
        self.assertEqual(self.facts(source, inert=False), [])

    def test_the_pasted_math_function(self):
        source = "#define sinf my_sinf\n#include <math.h>\n"
        self.assertEqual(self.facts(source), ["#define sinf"])
        self.assertEqual(self.facts(source, inert=False), [])

    def test_green_an_unrelated_name_and_the_products_own_text(self):
        source = ('#define private_count app_count\n#define APP_ALIAS other_name\n#define APP_WIDTH 2\n'
                  '#include "mbedtls/bignum.h"\n#include <math.h>\nstatic int app_count;\n'
                  'int f(void) { return app_count + APP_WIDTH; }\n')
        self.assertEqual(self.facts(source), [])

    def test_the_second_run_reads_the_same_files_and_keeps_constants_and_features(self):
        source = "#define APP_LEVEL_SEEN 2\n#define APP_FEATURE\n#define sinf my_sinf\n#include <math.h>\n"
        done, out = self.inert(self.preprocess(source))
        self.assertEqual(done.returncode, 0, done.stderr)
        text = (self.tmp / out).read_text()
        markers = {m.group(2) for m in map(cscan._MARKER.match, text.splitlines()) if m}
        self.assertTrue({MATH_H, CALLS_H} <= markers, markers)
        for name in ("__math_level_two", "__math_feature", "sinf", "cosf"):
            with self.subTest(name=name):
                self.assertRegex(text, r"\b%s\b" % name)
        self.assertNotIn("my_sinf", text.split('"%s" 1' % CALLS_H, 1)[1])

    def test_no_product_macro_no_second_compile(self):
        self.preprocess("#include <math.h>\n")
        done, out = self.inert(["false"])
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual((self.tmp / out).read_text(), "")

    def test_a_run_the_compiler_refuses_fails_the_action(self):
        self.preprocess("#define sinf my_sinf\n#include <math.h>\n")
        done, _ = self.inert(["false"])
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("second preprocessor run", done.stderr)

    def test_the_second_run_keeps_the_compiles_warnings(self):
        self.preprocess("#define sinf my_sinf\n#include <math.h>\n")
        done, _ = self.inert(["sh", "-c", 'echo "$@" >&2; exit 3', "cc", "-Werror"])
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("-Werror -E -ivfsoverlay", done.stderr)

    def test_another_units_command_fails_the_action(self):
        (self.tmp / "b.c").write_text("#include <math.h>\n", encoding="utf-8")
        command = self.preprocess("#define sinf my_sinf\n#include <math.h>\n")
        done, _ = self.inert(command[:-1] + ["b.c"])
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("the second run preprocessed b.c, the first run a.c", done.stderr)

    def test_a_header_that_is_no_input_fails_the_action(self):
        self.preprocess("#define sinf my_sinf\n#include <math.h>\n")
        (self.tmp / CALLS_H).unlink()
        done, _ = self.inert([CLANG, "-E", "a.c"])
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("mathcalls.h", done.stderr)


def host_math():
    """The installed clang's resource headers and the host's glibc, when its <math.h> builds names by pasting."""
    if CLANG is None:
        return None
    found = subprocess.run([CLANG, "-print-resource-dir"], capture_output=True, text=True, check=False).stdout.strip()
    done = subprocess.run([CLANG, "-E", "-dD", "-x", "c", "-", "-o", "-"], input="#include <math.h>\n",
                          capture_output=True, text=True, check=False)
    pasted = done.returncode == 0 and "#define __MATH_PRECNAME(" in done.stdout
    return (os.path.join(found, "include"), "/usr/include") if found and pasted else None


HOST = host_math()


@unittest.skipIf(HOST is None, "no clang with a glibc <math.h> that builds names by pasting")
class HostGlibc(Runs):
    def test_glibc_sinf(self):
        source = "#define sinf my_sinf\n#include <math.h>\n"
        self.assertEqual(self.facts(source, roots=HOST), ["#define sinf"])
        self.assertEqual(self.facts(source, roots=HOST, inert=False), [])

    def test_glibc_green(self):
        self.assertEqual(self.facts("#define APP_SIN app_sin\n#include <math.h>\n", roots=HOST), [])


class Wiring(unittest.TestCase):
    def test_every_facts_rule_runs_the_second_run_and_hands_it_to_the_scanner(self):
        rules = (REPO / "rules" / "facts.bzl").read_text(encoding="utf-8")
        for text in ('load("@prelude//cxx:comp_db.bzl", "CxxCompilationDbInfo")',
                     '"_inert": attrs.source(default = "gate//gate/rigor_lib:facts_inert.py")',
                     'cmd.add("--inert", name, _inert_run(ctx, name, preprocessed, command, markers))',
                     'ctx.actions.run(cmd, category = "c_inert", identifier = name)',
                     'fail("{}: no compile command for {} (#340); the compilation database has {}".format('):
            with self.subTest(text=text):
                self.assertIn(text, rules)
        for rule in ("c_facts", "c_san_facts", "c_android_facts", "c_msan_facts", "c_tsan_facts"):
            with self.subTest(rule=rule):
                self.assertRegex(rules, r"\n%s = rule\(impl = _facts_impl, " % rule)
        self.assertIn('name = "facts_inert.py"', (GATE_DIR / "rigor_lib" / "BUCK").read_text(encoding="utf-8"))

    def test_an_inert_run_of_no_unit_is_refused(self):
        done = subprocess.run([sys.executable, "-I", "-B", SCANNER, "--label", "//a:a", "--kind", "c_binary", "--nm",
                               "nm", "--gate-cell", "gate", "--product-cell", "root", "--product-root", ".", "--inert", "b.c.o", "b.i", "--out", "x"],
                              capture_output=True, text=True, timeout=60)
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("b.c.o", done.stderr)
