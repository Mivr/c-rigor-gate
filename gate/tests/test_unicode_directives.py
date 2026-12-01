"""#334: a product directive written after Unicode white space or a universal character name.

`clang -E` writes such a directive back as text while the compile honours it: an `#include` the compile enters is never
entered in the `-E` text the fact scanner reads, a `#define` is never expanded there, an `#undef` never undoes one. The
rule `unicode-directive` of `cscan.SOURCE_RULES` refuses a directive whose start, up to the white space after its name,
holds anything but a space, a tab, a form feed or a vertical tab. The clang table runs the installed clang and checks
that `-E` and the compile disagree on each refused spelling and agree on each one that passes; it is skipped only where
no clang is installed."""

import os
import re
import subprocess
import unittest

from rigor_lib import cscan, grade_structure, structure_judge, structure_scan
from tests.helpers import TempDirTestCase
from tests.test_directive_lexer import CLANG
from tests.test_mode_headers import GATE_MARKER

RULE = "unicode-directive"
FOREIGN = (("a no-break space", " "), ("an ideographic space", "　"), ("\\u00A0", "\\u00A0"),
           ("\\U000000A0", "\\U000000A0"), ("\\N{NO-BREAK SPACE}", "\\N{NO-BREAK SPACE}"), ("\\u{a0}", "\\u{a0}"),
           ("a Mongolian vowel separator", "\u180e"))
INCLUDE_SPELLINGS = (FOREIGN[0], FOREIGN[2], FOREIGN[4])
PLAIN = (("a tab", "\t"), ("a form feed", "\f"), ("a vertical tab", "\v"))
PLACES = ("before the #", "after the #", "after the name")
INTRODUCERS = ("#", "%:")


def directive(name, operands, blank, place, introducer="#"):
    head = {"before the #": blank + introducer + name + " ", "after the #": introducer + blank + name + " ",
            "after the name": introducer + name + blank}[place]
    return head + operands + "\n"


def include_text(blank, place, introducer="#"):
    return directive("include", '"x.h"', blank, place, introducer) + "int use(void) { return from_x_h; }\n"


def define_text(blank, place, introducer="#"):
    return directive("define", "V 7", blank, place, introducer) + "int v = V;\n"


def macro_text(blank, place, introducer="#"):
    return directive("define", "TWICE(x) ((x) * 2)", blank, place, introducer) + "int v = TWICE(3);\n"


def undef_text(blank, place, introducer="#"):
    return "#define V 7\n" + directive("undef", "V", blank, place, introducer) + "int V;\n"


TABLE = (("#include", include_text, 1, "int from_x_h;"), ("#define V", define_text, 1, "int v = 7;"),
         ("#define TWICE(x)", macro_text, 1, "int v = ((3) * 2);"), ("#undef", undef_text, 2, "int V;"))


def refused(text):
    return [line for line, rule, _ in cscan.source_refusals(text) if rule == RULE]


class Refusals(unittest.TestCase):
    def test_an_include_after_a_no_break_space_is_refused_in_each_spelling(self):
        for name, blank in INCLUDE_SPELLINGS:
            with self.subTest(spelling=name):
                self.assertEqual(refused('int a;\n' + blank + '#include "x.h"\n'), [2])

    def test_define_and_undef_with_a_foreign_space_are_refused(self):
        for name, blank in FOREIGN:
            for text in ("#" + blank + "define V 7\n", "#define" + blank + "V 7\n", blank + "#undef V\n",
                         "%:" + blank + "define V 7\n", "#define V 7\n#if 1\n" + blank + "%:undef V\n#endif\n"):
                with self.subTest(spelling=name, text=text):
                    self.assertEqual(len(refused(text)), 1)

    def test_every_place_and_directive_of_the_table_is_refused(self):
        for name, blank in FOREIGN:
            for place in PLACES:
                for introducer in INTRODUCERS:
                    for row, text, line, _ in TABLE:
                        with self.subTest(spelling=name, place=place, introducer=introducer, directive=row):
                            self.assertEqual(refused(text(blank, place, introducer)), [line])

    def test_it_is_read_through_splices_trigraphs_and_comments(self):
        for text in ("#\\\n define V 7\n", "??=\\u00a0define V 7\n", "/* a\n */　#include \"x.h\"\n",
                     "#/**/ undef V\n", "??/u00a0#define V 7\n"):
            with self.subTest(text=text):
                self.assertEqual(refused(text), [1])

    def test_a_space_tab_form_feed_or_vertical_tab_passes(self):
        for name, blank in PLAIN + (("a space", " "),):
            for place in PLACES:
                for introducer in INTRODUCERS:
                    for row, text, _, _ in TABLE:
                        with self.subTest(spelling=name, place=place, introducer=introducer, directive=row):
                            self.assertEqual(cscan.source_refusals(text(blank, place, introducer)), [])

    def test_a_foreign_space_outside_a_directives_start_passes(self):
        text = ("#define V  7\n#define W(a) a\\u00a0+ 1\nint x = 1;\nconst char *s = \" #include\";\n"
                "/*  #include \"x.h\" */\n//  #define V 7\n#include \"x.h\"\n")
        self.assertEqual(cscan.source_refusals(text), [])

    def test_a_line_marker_after_one_keeps_its_own_rule_first(self):
        found = cscan.source_refusals(' # 1 "x" 1\n')
        self.assertEqual([rule for _, rule, _ in found], ["line-marker", RULE])


class ProductFiles(TempDirTestCase):
    """The rule reaches a product source and a header through every path of #331."""

    def module(self, header):
        base = self.sub("m%d" % len(os.listdir(self.tmp)))
        (base / "core").mkdir()
        files = {"core/core.c": '#include "core.h"\nint core_add(int a) { return a; }\n',
                 "core/core.h": "int core_add(int a);\n", "core/evil.h": header}
        for name, text in files.items():
            (base / name).write_text(text, encoding="utf-8")
        return base, [str(base / name) for name in sorted(files)]

    @staticmethod
    def files(base):
        """The module's files as the action reads them, below its working directory `base` (#402)."""
        return structure_scan.Files([], output_root=cscan.OutputRoot("v2", str(base)), cscan=cscan, product_cell="root",
                                    product_root=".")

    def test_a_declared_header_with_one_is_refused(self):
        for name, blank in INCLUDE_SPELLINGS:
            with self.subTest(spelling=name):
                base, declared = self.module("int core_evil(void);\n" + blank + '#include "x.h"\n')
                pattern = "^" + re.escape("core/evil.h:2: a directive after Unicode white space") + ".*" + re.escape(RULE)
                with self.assertRaisesRegex(structure_scan.ScanError, pattern):
                    structure_scan.check_declared(declared, self.files(base))

    def test_a_source_the_compiler_read_with_one_is_refused(self):
        base, _ = self.module("int core_evil(void);\n")
        (base / "core" / "core.c").write_text('\\N{NO-BREAK SPACE}#include "evil.h"\n', encoding="utf-8")
        files = structure_scan.Files([], (), [GATE_MARKER], output_root=cscan.OutputRoot("v2", str(base)), product_cell="root", product_root=".")
        with self.assertRaisesRegex(structure_scan.ScanError, re.escape("core/core.c:1: a directive after Unicode")):
            structure_scan.check_read({str(base / "core" / "core.c")}, files)

    def test_plain_white_space_passes(self):
        base, declared = self.module('\f#include "core.h"\n#\vdefine V 7\n#undef\tV\n')
        structure_scan.check_declared(declared, self.files(base))

    def test_a_header_only_modules_header_with_one_is_refused(self):
        tree = self.sub("t")
        (tree / "kit").mkdir()
        (tree / "kit" / "kit.h").write_text("#ifndef K\n#define K\n\\u00A0#include \"x.h\"\n#endif\n", encoding="utf-8")
        facts = {"root//kit:kit_facts": {"kind": "c_library", "srcs": [], "facts_deps": [], "facts_name": "kit",
                                         "unit": "root//kit:kit"}}
        _, header_only, _ = grade_structure.parse_all(facts, {"root//kit:kit_mutsrc": {"headers": ["root//kit/kit.h"]}})
        found = structure_judge.header_only_findings(str(tree), grade_structure.header_only_plan(header_only))
        self.assertEqual([(f["rule"], f["file"], f["line"], f["check"]) for f in found],
                         [("refused-source", "kit/kit.h", 3, RULE)])


@unittest.skipIf(CLANG is None, "no clang installed")
class ClangTable(TempDirTestCase):
    """`-E -P` against the compile (`-fsyntax-only`) of the installed clang, `-std=c17`, on each row. Before the `#` the
    `-E` text holds the directive as text and `-E` succeeds; after the `#` or the name `-E` fails (measured with clang 19,
    21 and 22). Either way the compile honours what the `-E` text does not."""

    def clang(self, text, *flags):
        (self.tmp / "x.h").write_text("int from_x_h;\n", encoding="utf-8")
        (self.tmp / "t.c").write_bytes(text.encode("utf-8"))
        return subprocess.run([CLANG, "-std=c17", "-I.", *flags, "-x", "c", "t.c"], capture_output=True, cwd=self.tmp,
                              timeout=60)

    def readings(self, text, seen):
        compiled = self.clang(text, "-fsyntax-only")
        expanded = self.clang(text, "-E", "-P")
        shown = expanded.returncode == 0 and seen in expanded.stdout.decode("utf-8", "replace")
        return compiled.returncode == 0, shown, expanded.returncode

    def test_e_and_the_compile_disagree_on_each_refused_spelling(self):
        for name, blank in FOREIGN:
            for place in PLACES:
                for row, text, line, seen in TABLE:
                    with self.subTest(spelling=name, place=place, directive=row):
                        compiled, shown, code = self.readings(text(blank, place), seen)
                        self.assertEqual((compiled, shown), (True, False))
                        self.assertEqual(code == 0, place == "before the #")
                        self.assertEqual(refused(text(blank, place)), [line])

    def test_e_and_the_compile_agree_on_each_spelling_that_passes(self):
        for name, blank in PLAIN:
            for place in PLACES:
                for introducer in INTRODUCERS:
                    for row, text, _, seen in TABLE:
                        with self.subTest(spelling=name, place=place, introducer=introducer, directive=row):
                            self.assertEqual(self.readings(text(blank, place, introducer), seen), (True, True, 0))
                            self.assertEqual(cscan.source_refusals(text(blank, place, introducer)), [])


if __name__ == "__main__":
    unittest.main()
