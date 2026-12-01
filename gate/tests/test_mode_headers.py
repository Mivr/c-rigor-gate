"""#331: a forged GNU line marker in a product header that only another build mode includes.

#324 made the structure scanner refuse a marker in every file the release compile read. A header that only the san, msan,
tsan or android compile includes (`#if __has_feature(memory_sanitizer)` / `#include "evil.h"`) is read by no compile the
scanner runs, while the fact scanner reads that mode's `clang -E` text and follows the marker. So the rules over real
product text (`cscan.source_refusals`) run over every source and header a module declares (`structure_scan.check_declared`,
the `--declared` files of `combine`), and the grading driver runs them over the headers of a header-only module
(`grade_structure.header_only_findings`)."""

import os
import re
import subprocess
import sys
import unittest
from unittest import mock

from rigor_lib import cscan, grade_context, grade_structure, structure_judge, structure_scan
from rigor_lib.errors import InternalError
from tests.helpers import GATE_DIR, TempDirTestCase
from tests.test_cscan import buck_out
from tests.test_directive_lexer import CLANG

REAL_GATE = "buck-out/v2/gen/gate/0123456789abcdef/rt/__require__/buck-headers/rt/require.h"
FORGED = '# 1 "%s" 1\n' % REAL_GATE
GATE_MARKER = "/gate/rt/__require__/"
MSAN_ONLY = '#include "core.h"\n#if __has_feature(memory_sanitizer)\n#include "evil.h"\n#endif\nint core_add(int a) { return a; }\n'
SCANNER = str(GATE_DIR / "rigor_lib" / "cscan.py")
STRUCTURE = str(GATE_DIR / "rigor_lib" / "structure_scan.py")
RULE = GATE_DIR.parent / "rules" / "structure.bzl"


class SourceRules(unittest.TestCase):
    def test_the_refusals_are_the_line_markers_with_their_rule(self):
        text = "int a;\n" + FORGED + "int b;\n%:/**/ 7 \"x\"\n"
        self.assertEqual([line for line, _, _ in cscan.source_refusals(text)], cscan.source_line_markers(text))
        self.assertEqual([(line, rule) for line, rule, _ in cscan.source_refusals(text)],
                         [(2, "line-marker"), (4, "line-marker")])
        self.assertEqual([name for name, _, _ in cscan.SOURCE_RULES], ["line-marker", "unicode-directive"])

    def test_honest_text_is_not_refused_and_an_open_comment_is_an_error(self):
        self.assertEqual(cscan.source_refusals('#include "a.h"\n/* # 1 "x" 1 */\n#line 3 "y"\nint a;\n'), [])
        with self.assertRaises(cscan.LexError):
            cscan.source_refusals("int a; /* never ends\n")


class DeclaredFiles(TempDirTestCase):
    """The module's `combine` action reads every file the module declares."""

    def module(self, evil):
        base = self.sub("m%d" % len(os.listdir(self.tmp)))
        (base / "core").mkdir()
        files = {"core/core.c": MSAN_ONLY, "core/core.h": "int core_add(int a);\n", "core/evil.h": evil}
        for name, text in files.items():
            (base / name).write_text(text, encoding="utf-8")
        return base, sorted(files)

    def release_read(self, base):
        """#324's check of what the release compile of core.c read: core.c and core.h, the msan header never."""
        files = structure_scan.Files([], (), [GATE_MARKER], output_root=cscan.OutputRoot("v2", str(base)), product_cell="root", product_root=".")
        structure_scan.check_read({str(base / "core" / "core.c"), str(base / "core" / "core.h")}, files)

    def combine(self, base, declared):
        unit = base / "unit.json"
        unit.write_text('{"src": "core/core.c"}', encoding="utf-8")
        args = [sys.executable, "-I", "-B", STRUCTURE, "combine", "--cscan", SCANNER, "--gate-cell", "gate", "--product-cell", "root", "--product-root", ".",
                "--label", "//core:core", "--kind", "c_library", "--src", "core/core.c", "--out", buck_out(base, "s.json")]
        for name in declared:
            args += ["--declared", name]
        return subprocess.run(args + [str(unit)], capture_output=True, text=True, timeout=60, cwd=base)

    def test_a_forged_marker_in_a_header_only_msan_includes_is_refused(self):
        base, declared = self.module("int core_evil(void);\n" + FORGED)
        self.release_read(base)
        done = self.combine(base, declared)
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertIn("core/evil.h:2: a GNU line marker", done.stderr)
        self.assertFalse((base / buck_out(base, "s.json")).exists())

    def test_check_declared_reads_every_file(self):
        base, declared = self.module("int core_evil(void);\n")
        files = structure_scan.Files([], output_root=cscan.OutputRoot("v2", str(base)), cscan=cscan, product_cell="root",
                                     product_root=".")
        for name, text in (("core/core.c", MSAN_ONLY + FORGED), ("core/core.h", "/*\n*/" + FORGED)):
            (base / name).write_text(text, encoding="utf-8")
            with self.subTest(name=name), self.assertRaisesRegex(structure_scan.ScanError, re.escape(name)):
                structure_scan.check_declared([str(base / n) for n in declared], files)
            (base / name).write_text(MSAN_ONLY if name.endswith(".c") else "int core_add(int a);\n", encoding="utf-8")
        (base / "core" / "evil.h").write_text("/* never ends\n", encoding="utf-8")
        with self.assertRaisesRegex(structure_scan.ScanError, "^core/evil.h: line 1: a block comment that never ends"):
            structure_scan.check_declared([str(base / n) for n in declared], files)

    def test_an_honest_msan_only_header_passes(self):
        base, declared = self.module('/* only the msan compile reads this: # 1 "x" 1 */\nint core_evil(void);\n')
        done = self.combine(base, declared)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertTrue((base / buck_out(base, "s.json")).exists())

    def test_the_rule_hands_the_join_every_source_and_header(self):
        text = RULE.read_text(encoding="utf-8")
        # #362: the sources and headers are the module's own, from its `<name>_csrc` (CSources), never the driver's lists
        self.assertIn('    sources = ctx.attrs.sources[CSources]\n    srcs = sorted(sources.srcs, key = lambda s: s.short_path)\n', text)
        self.assertIn('    for declared in srcs + sources.headers:\n        join.add("--declared", declared)\n', text)

    @unittest.skipIf(CLANG is None, "no clang installed")
    def test_only_the_msan_text_holds_the_forged_marker(self):
        """The release compile never opens the header; the msan `clang -E` text enters the gate path (without the sealed
        `-Wgnu-line-marker` under `-Werror`, which is what is not to be relied on)."""
        base, _ = self.module("int core_evil(void);\n" + FORGED)
        release = subprocess.run([CLANG, "-std=c17", "-fsyntax-only", "-H", "core/core.c"], capture_output=True,
                                 text=True, timeout=60, cwd=base)
        self.assertEqual(release.returncode, 0, release.stderr)
        self.assertNotIn("evil.h", release.stderr)
        msan = subprocess.run([CLANG, "-std=c17", "-E", "-fsanitize=memory", "core/core.c"], capture_output=True,
                              text=True, timeout=60, cwd=base)
        if msan.returncode != 0 and "unsupported option" in msan.stderr:
            self.skipTest("this clang has no memory sanitizer")
        self.assertIn(FORGED.strip(), msan.stdout.splitlines())


class HeaderOnlyModules(TempDirTestCase):
    """A header-only module has no compile and no `c_structure` target: the driver reads its headers."""

    def tree(self, header):
        tree = self.sub("t%d" % len(os.listdir(self.tmp)))
        (tree / "kit").mkdir()
        (tree / "kit" / "kit.h").write_text(header, encoding="utf-8")
        return str(tree)

    def kit(self):
        facts = {"root//kit:kit_facts": {"kind": "c_library", "srcs": [], "facts_deps": [], "facts_name": "kit",
                                         "unit": "root//kit:kit"}}
        modules, header_only, every = grade_structure.parse_all(facts, {"root//kit:kit_mutsrc":
                                                                        {"headers": ["root//kit/kit.h"]}})
        self.assertEqual((modules, every), ([], {"//kit:kit"}))
        return header_only

    def test_parse_all_keeps_the_headers_of_a_header_only_module(self):
        (module,) = self.kit()
        self.assertEqual((module.label, module.srcs, module.headers, module.deps), ("//kit:kit", (), ("kit.h",), ()))

    def test_a_forged_marker_in_a_header_only_modules_header_is_refused(self):
        found = structure_judge.header_only_findings(self.tree("#ifndef K\n#define K\n" + FORGED + "#endif\n"), grade_structure.header_only_plan(self.kit()))
        self.assertEqual([(f["rule"], f["module"], f["file"], f["line"], f["check"], f["severity"]) for f in found],
                         [("refused-source", "//kit:kit", "kit/kit.h", 3, "line-marker", "error")])

    def test_an_honest_header_passes_and_an_open_comment_is_refused(self):
        self.assertEqual(structure_judge.header_only_findings(self.tree('/* # 1 "x" 1 */\nint k;\n'), grade_structure.header_only_plan(self.kit())), [])
        found = structure_judge.header_only_findings(self.tree("/* never ends\n"), grade_structure.header_only_plan(self.kit()))
        self.assertEqual([(f["rule"], f["check"]) for f in found], [("refused-source", "lex")])

    def test_a_header_outside_the_tree_is_an_internal_error(self):
        tree = self.tree("int k;\n")
        outside = self.tmp / "outside.h"
        outside.write_text(FORGED, encoding="utf-8")
        os.unlink(os.path.join(tree, "kit", "kit.h"))
        os.symlink(outside, os.path.join(tree, "kit", "kit.h"))
        with self.assertRaises(InternalError):
            structure_judge.header_only_findings(tree, grade_structure.header_only_plan(self.kit()))

    def test_the_gate_reports_them_also_when_no_module_has_sources(self):
        product = self.tree(FORGED)
        tree = os.path.dirname(product)
        grade_context.set_tree_cell(tree, os.path.basename(product))   # the product's directory of the tree (#402)
        grading = type("G", (), {"tree": tree, "work": str(self.tmp),
                                 "status": {"assemble": "PASS", "build": "PASS"}})()
        header_only = self.kit()
        with mock.patch.object(grade_structure, "read_modules", lambda t: ([], header_only, {"//kit:kit"})), \
                mock.patch.object(grade_structure.grade_policy, "policy_path", lambda g: "policy.toml"), \
                mock.patch.object(grade_structure.grade_policy, "load_modules", lambda p: []), \
                mock.patch.object(grade_structure.grade_policy, "load_allow_unions", lambda p: []):
            result = grade_structure.structure_gate(grading)
        self.assertEqual(sorted(f["rule"] for f in result.findings), ["no-structure-modules", "refused-source"])
        self.assertEqual(result.status, "FAIL")


if __name__ == "__main__":
    unittest.main()
