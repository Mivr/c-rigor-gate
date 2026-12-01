"""#330: one lexer of C source text in the gate, `cscan.lex` (translation phases 1 to 3 as clang 22 does them; its
logical lines, with the physical line each starts on, are `cscan.logical_lines`). Every reader of directive text in
`gate/rigor_lib` uses it: the line-marker refusal (#324), the gate headers' guards (#320) and names (#325), the structure
scanner's wrapper test and the decoupling scans. Before, `cscan.header_directives` and `structure_scan.strip_comments`
joined only an exact backslash-newline and knew no trigraph, `%:`, byte order mark, NUL, Unicode space, header name or
raw `#error` text, and `decoupling_scan.strip` was a fourth copy.

The differential tables run the installed clang (the newest `clang-N` on the path, `-std=c17`) and check that the lexer
reads exactly the directives clang honours. What clang honours is read from its compile (`-fsyntax-only`: the macros it
defines, `-Wunused-macros`; the file it says a line is in; what `-H` enters), not from its `-E` output: `clang -E` leaves a
directive after a Unicode space or a universal character name unprocessed, which the compile honours (measured with clang
19, 21 and 22). The tables are skipped only where no clang is installed. A case that needs a newer clang than the one
installed (`#embed` is clang 19) only checks that the lexer misses nothing clang reads."""

import os
import re
import shutil
import subprocess
import unittest

from rigor_lib import cscan, decoupling_scan, structure_scan
from tests.helpers import GATE_DIR, TempDirTestCase

LIB = GATE_DIR / "rigor_lib"
FORGED = '# 1 "x" 1\n'
PROBE = "#define PROBE 1\n"
# The cases of #327 (`test_gate_origin.ForgedLineMarker.test_white_space_and_comments_are_read_as_clang_reads_them`) and
# of the forged-marker tests, as (name, text around the directive `{p}`, or `{rest}` after its `#`, the oldest clang that
# reads it so).
HONOURED = (
    ("a byte order mark", "\ufeff{p}", 0), ("a NUL", "\x00{p}", 0), ("a NUL after the #", "#\x00{rest}", 0),
    ("a no-break space", "\u00a0{p}", 0), ("an ideographic space", "\u3000{p}", 0),
    ("a universal character name", "\\u00a0{p}", 0), ("a long one", "\\U000000A0{p}", 0),
    ("a named one", "\\N{{NO-BREAK SPACE}}{p}", 0), ("a delimited one", "\\u{{a0}}{p}", 0),
    ("#pragma GCC dependency", "#pragma GCC dependency <d/*x.h>\n{p}/* */\n", 0),
    ("#pragma clang dependency", "%:pragma clang /**/ dependency <d/*x.h>\n{p}/* */\n", 0),
    ("#embed", "#embed <d/*x.h>\n{p}/* */\n", 19), ("__has_embed", "#if __has_embed(<d/*x.h>)\n#endif\n{p}/* */\n", 19),
    ("#warning", "#warning a /* b\n{p}/* */\n", 0), ("#error", "# /**/ error/*\n{p}*/\n", 0),
    ("%: and a comment", "%:/**/{rest}", 0), ("??=", "??={rest}", 0), ("a splice", "#\\\n{rest}", 0),
    ("a splice with white space after it", "#\\ \t\n{rest}", 0), ("a ??/ splice", "#??/\n{rest}", 0),
    ("a comment across lines before it", "int a;\n/* a\n */ {p}", 0), ("a CR LF file", "int a;\r\n{p}", 0),
    ("a no-break space after the #", "#\u00a0{rest}", 0),
)
NOT_HONOURED = (
    ("#define with a header name", "#define H <d/*x.h>\n{p}*/\n", 0),
    ("#pragma dependency", "#pragma dependency <d/*x.h>\n{p}*/\n", 0), ("#errors", "#errors /*\n{p}*/\n", 0),
    ("a byte order mark after the start", "int a;\n\ufeff{p}", 0),
    ("after code and a comment across lines", "int x; /*\n*/ {p}", 0), ("a spliced line comment", "// a \\\n{p}", 0),
    ("a splice with white space after code", "int x; \\ \n{p}", 0), ("a character literal", "char c = '\\\n{p}';", 0),
)
_READ = re.compile(r"([0-9])|(define|undef)\b%s(%s)" % (cscan.SPACE, cscan._IDENT_TEXT))
_DIAGNOSTIC = re.compile(r"^(.+?):([0-9]+):([0-9]+): (?:warning|error): (.*)$", re.M)
_OUTPUT_MARKER = re.compile(r'# ([0-9]+) "((?:[^"\\]|\\.)*)"((?: [0-9]+)*)$')
ONCE = "enum { ONCE_ENUMERATOR };\n"


def newest_clang():
    for major in range(40, 14, -1):
        found = shutil.which("clang-%d" % major)
        if found:
            return found
    return shutil.which("clang")


CLANG = newest_clang()


def clang_major():
    found = re.search(r"clang version ([0-9]+)", subprocess.run([CLANG, "--version"], capture_output=True,
                                                                  text=True, check=False).stdout)
    return int(found.group(1)) if found else 0


MAJOR = clang_major() if CLANG else 0


def cases(table, probe):
    return [(name, template.format(p=probe, rest=probe[1:]), since) for name, template, since in table]


def lexer_reads(text):
    """[(kind, name, first line, last line)] of the `#define` (the macro) and GNU line marker directives of `text` as the
    lexer reads them, with the physical lines their logical line spans."""
    lines = cscan.logical_lines(text)
    found = []
    for index, (start, logical) in enumerate(lines):
        body = cscan.directive_text(logical)
        read = _READ.match(body) if body is not None else None
        if read:
            last = lines[index + 1][0] - 1 if index + 1 < len(lines) else start + text.count("\n")
            found.append(("marker", None, start, last) if read.group(1) else (read.group(2), read.group(3), start, last))
    return found


class Clang:
    """clang (`-std=c17`) run on files in `directory`, and what it honoured."""

    def __init__(self, directory):
        self.directory = directory
        (directory / "d").mkdir(exist_ok=True)
        (directory / "d" / "*x.h").write_text("", encoding="utf-8")
        (directory / "a.h").write_text("int a_h;\n", encoding="utf-8")

    def run(self, name, text, *flags):
        (self.directory / name).write_bytes(text.encode("utf-8"))
        embed = ["--embed-dir=."] if MAJOR >= 19 else []
        done = subprocess.run([CLANG, "-std=c17", "-I.", *embed, *flags, "-x", "c", name], cwd=self.directory,
                              capture_output=True, check=False)
        return done.returncode, done.stdout.decode("utf-8", "replace"), done.stderr.decode("utf-8", "replace")

    def reads(self, text):
        """[(kind, name, line)] of the `#define` and GNU line marker directives the compile honoured in `text` (h.h): each
        macro it defines (`-Wunused-macros`, at the line of its name), and a marker when a `#warning` after the text is
        in another file (its line is where the marker must have been)."""
        text = text + ("" if text.endswith("\n") else "\n")
        _, _, errors = self.run("h.h", text + "#warning END\n", "-fsyntax-only", "-Wunused-macros")
        physical = text.encode("utf-8").split(b"\n")
        found = []
        for file, line, column, message in _DIAGNOSTIC.findall(errors):
            if file == "h.h" and message.startswith("macro is not used"):
                name = re.match(rb"[A-Za-z_][A-Za-z_0-9]*", physical[int(line) - 1][int(column) - 1:])
                found.append(("define", name.group().decode(), int(line)))
            elif message.startswith("END") and file != "h.h":
                found.append(("marker", None, text.count("\n") + 1 - int(line)))
        return sorted(found, key=lambda read: read[2])

    def guarded(self, text, guard):
        """Whether `guard` guards `text` (h.h) for the compile: two includes define the guard and declare `ONCE` once."""
        (self.directory / "h.h").write_bytes(text.encode("utf-8"))
        main = '#include "h.h"\n#include "h.h"\n#ifndef %s\n#error unguarded\n#endif\n' % guard
        return self.run("m.c", main, "-fsyntax-only")[0] == 0

    def entered(self, text):
        """The files the compile of `text` (w.c) entered from it (`-H`), and whether its own text holds a token."""
        _, _, trace = self.run("w.c", text, "-fsyntax-only", "-H")
        entered = [os.path.normpath(line[2:]) for line in trace.split("\n") if line.startswith(". ")]
        code, out, _ = self.run("w.c", text, "-E")
        current, tokens = None, False
        for raw in out.split("\n"):
            marker = _OUTPUT_MARKER.match(raw)
            if marker:
                current = marker.group(2)
            elif current == "w.c" and raw.strip():
                tokens = True
        return entered, tokens or code != 0


def same_reading(test, lexer, clang):
    test.assertEqual([read[:2] for read in lexer], [read[:2] for read in clang])
    for (_, _, first, last), (_, _, line) in zip(lexer, clang):
        test.assertTrue(first <= line <= last, (first, line, last))


# (name, header text with `{body}` inside its guard, the guard clang reads): `include_guard` reads the same.
GUARDS = (
    ("%:", "%:ifndef G_H\n%:define G_H\n{body}%:endif\n", "G_H"),
    ("??=", "??=ifndef G_H\n??=define G_H\n{body}??=endif\n", "G_H"),
    ("a splice with white space after it", "#ifndef \\  \nG_H\n# \\\t\ndefine G_H\n{body}#endif\n", "G_H"),
    ("a comment across lines", "/* #ifndef NOT_IT\n */ #ifndef /* a\n */ G_H\n#define /*\n*/ G_H\n{body}#endif\n", "G_H"),
    ("a byte order mark", "\ufeff#ifndef G_H\n#define G_H\n{body}#endif\n", "G_H"),
    ("a NUL and a no-break space", "#\x00ifndef\u00a0G_H\n#define\x00G_H 1\n{body}#endif\n", "G_H"),
    ("a ??/ splice", "#ifndef ??/\nG_H\n#define G_H\n{body}#endif\n", "G_H"),
    ("a spliced line comment", "// a \\\n#ifndef NOT_IT\n#ifndef G_H\n#define G_H\n{body}#endif\n", "G_H"),
    ("a comment in #warning text", "#ifndef G_H\n#define G_H\n#warning /*\n{body}#endif\n", "G_H"),
)
# (name, header text, a name that is no guard for clang): `include_guard` stops the scanner.
NO_GUARDS = (
    ("a splice with white space after code", "int x; \\ \n#ifndef G_H\n#define G_H\n{body}#endif\n", "G_H"),
    ("a define of another name", "%:ifndef G_H\n??=define H_H\n{body}#endif\n", "G_H"),
)
# Not a guard for `include_guard` only (its first two directives must be the guard).
NOT_FIRST = (("after a header name", "#include <d/*x.h>\n#ifndef G_H\n#define G_H\n{body}#endif\n", "G_H"),
             ("a comment that never ends", "#ifndef G_H\n#define G_H\n{body}/* open\n", "G_H"))
# (name, main file text, (a wrapper as clang reads it, what `check_wrapper` decides)): `check_wrapper` never accepts what
# clang does not read as only includes; it refuses some spellings clang accepts (`%:`, a NUL), which is stricter.
WRAPPERS = (
    ("plain", '#include "a.h"\n', (True, True)),
    ("a byte order mark", '\ufeff#include "a.h"\n', (True, True)),
    ("a splice with white space after it", '#include \\  \n"a.h"\n', (True, True)),
    ("??=", '??=include "a.h"\n', (True, True)),
    ("a comment across lines", '/* x\n */ #include "a.h" /* y\n */\n', (True, True)),
    ("%:", '%:include "a.h"\n', (True, False)), ("a NUL", '#include\x00"a.h"\n', (True, False)),
    ("code after a splice", '#include "a.h" \\ \nint x;\n', (True, False)),
    ("code after #warning", '#include "a.h"\n#warning /*\nint x;\n/* */\n', (False, False)),
    ("an include after #warning text", '#warning /*\n#include "a.h"\n/* */\n', (True, False)),
    ("an include after a header name", '#include <d/*x.h>\n#include "a.h"\n/* */\n', (True, False)),
    ("code after a CR LF", '#include "a.h"\r\nint x;\r\n', (False, False)),
)


@unittest.skipIf(CLANG is None, "no clang installed")
class DirectivesAsClangReadsThem(TempDirTestCase):
    def setUp(self):
        super().setUp()
        self.clang = Clang(self.tmp)

    def check(self, table, probe, key, honoured):
        for name, text, since in cases(table, probe):
            with self.subTest(name=name, probe=probe):
                lexer, clang = lexer_reads(text), self.clang.reads(text)
                if MAJOR < since:
                    self.assertTrue(all(read[:2] in [found[:2] for found in lexer] for read in clang), (lexer, clang))
                    continue
                same_reading(self, lexer, clang)
                self.assertEqual(key in [read[:2] for read in clang], honoured, clang)

    def test_the_327_table_with_a_forged_marker(self):
        self.check(HONOURED, FORGED, ("marker", None), True)
        self.check(NOT_HONOURED, FORGED, ("marker", None), False)

    def test_the_327_table_with_a_define(self):
        self.check(HONOURED, PROBE, ("define", "PROBE"), True)
        self.check(NOT_HONOURED, PROBE, ("define", "PROBE"), False)

    def test_line_markers_are_the_ones_clang_follows(self):
        for name, text, since in cases(HONOURED, FORGED) + cases(NOT_HONOURED, FORGED):
            if MAJOR >= since:
                with self.subTest(name=name):
                    lexer = [first for kind, _, first, _ in lexer_reads(text) if kind == "marker"]
                    self.assertEqual(cscan.source_line_markers(text), lexer)
                    self.assertEqual(bool(lexer), ("marker", None) in [read[:2] for read in self.clang.reads(text)])

    def test_guards(self):
        for name, text, guard in GUARDS + NOT_FIRST[:1]:
            with self.subTest(name=name):
                self.assertTrue(self.clang.guarded(text.format(body=ONCE), guard))
        for name, text, guard in NO_GUARDS:
            with self.subTest(name=name):
                self.assertFalse(self.clang.guarded(text.format(body=ONCE), guard))

    def test_includes(self):
        for name, text, (wrapper, _) in WRAPPERS:
            with self.subTest(name=name):
                entered, tokens = self.clang.entered(text)
                found = decoupling_scan.includes(text)
                self.assertTrue(set(entered) <= set(found), (entered, found))
                self.assertEqual(not tokens and bool(entered), wrapper, (entered, tokens))


class GuardSpellings(TempDirTestCase):
    """`include_guard` reads a guard as clang does (the tables above are checked against clang)."""

    def guard(self, text):
        path = self.tmp / "h.h"
        path.write_bytes(text.format(body=ONCE).encode("utf-8"))
        return cscan.include_guard(str(path))

    def test_a_guard_is_read_after_every_spelling_clang_accepts(self):
        for name, text, guard in GUARDS:
            with self.subTest(name=name):
                self.assertEqual(self.guard(text), guard)

    def test_none_where_clang_sees_none(self):
        for name, text, _ in NO_GUARDS + NOT_FIRST:
            with self.subTest(name=name):
                with self.assertRaises(SystemExit):
                    self.guard(text)

    def test_the_names_of_a_header_spelled_so(self):
        text = "%:ifndef G_H\n??=define G_H\n#warning a /* b\ntypedef int g_t;\n#define G_M(arg) (arg + g_t_max)\n"
        self.assertEqual(cscan.header_names(text), {"G_H", "g_t", "G_M", "g_t_max"})
        self.assertEqual(cscan.header_late_names(text), {"G_H", "g_t", "G_M", "g_t_max"})


class Wrappers(TempDirTestCase):
    """`structure_scan.check_wrapper` reads the main file with the one lexer."""

    def test_the_table(self):
        (self.tmp / "a.h").write_text("int a_h;\n", encoding="utf-8")
        header, files = str(self.tmp / "a.h"), structure_scan.Files([], product_cell="root", product_root=".")
        for name, text, (_, accepted) in WRAPPERS:
            with self.subTest(name=name):
                (self.tmp / "w.c").write_bytes(text.encode("utf-8"))
                if accepted:
                    structure_scan.check_wrapper(str(self.tmp / "w.c"), ". %s\n" % header, {header}, files)
                else:
                    with self.assertRaises(structure_scan.ScanError):
                        structure_scan.check_wrapper(str(self.tmp / "w.c"), ". %s\n" % header, {header}, files)


class DecouplingIncludes(unittest.TestCase):
    def test_includes_clang_reads_that_were_missed(self):
        for text in ('%:include "a.h"\n', '??=include "a.h"\n', '\ufeff#include "a.h"\n', '#include\u00a0"a.h"\n',
                     '#warning /*\n#include "a.h"\n/* */\n', '#include <d/*x.h>\n#include "a.h"\n/* */\n'):
            with self.subTest(text=text):
                self.assertIn("a.h", decoupling_scan.includes(text))


class CompilerOutput(unittest.TestCase):
    """In `clang -E` output the scanner follows a line marker only as clang writes its own (`# N "file" flags`), and
    reads a definition or a pragma that clang -E left unprocessed (after a Unicode space, a universal character name or
    `%:`), which the compile honours."""

    def test_a_marker_only_as_clang_writes_it(self):
        self.assertTrue(cscan._MARKER.match('# 1 "x" 1 3'))
        for text in (' # 1 "x" 1', '#  1 "x"', '\u00a0# 1 "x" 1', '%: 1 "x"', '# \u0661 "x"', '#\t1 "x"'):
            with self.subTest(text=text):
                self.assertIsNone(cscan._MARKER.match(text))

    def test_a_definition_or_pragma_the_compile_honours(self):
        for text in ("#define X 1", "  #  define X 1", "\u00a0#define X 1", "\\u00a0#define X 1", "%:define X 1",
                     "#\x00define\u3000X 1"):
            with self.subTest(text=text):
                self.assertEqual(cscan._DEFINITION.match(text).group(2), "X")
        for text in ("  #  pragma once", "\\u00a0#pragma once", "\u00a0%:pragma once"):
            with self.subTest(text=text):
                self.assertEqual(cscan._PRAGMA.match(text).group(1).strip(), "once")


class OneLexer(unittest.TestCase):
    """No module of `gate/rigor_lib` other than `cscan` joins line splices or strips comments itself (as `test_gate_origin
    .OneRule` pins the path walk): the copies of #320, the structure scanner and the decoupling scans are gone."""

    COPY = re.compile(r"""\.replace\(\s*["']\\\\(?:\\r)?\\n["']|["']/\*["']|["']\*/["']|==\s*["']//["']|\\\*/""")

    def test_the_old_copies_are_gone(self):
        for name in ("_source_lines", "source_text", "_COMMENT_OR_LITERAL", "_DIRECTIVE_LINE"):
            self.assertFalse(hasattr(cscan, name), name)
        for name in ("_spliced", "_unmark", "_literal_end", "_SPLICE"):
            self.assertFalse(hasattr(decoupling_scan, name), name)

    def test_no_other_module_lexes_comments_or_splices(self):
        hits = set()
        for path in sorted(LIB.glob("*.py")):
            if any(self.COPY.search(line) for line in path.read_text(encoding="utf-8").splitlines()):
                hits.add(path.name)
        self.assertEqual(hits, {"cscan.py"})

    def test_the_readers_call_it(self):
        calls = []

        class Spy:
            LexError = cscan.LexError

            @staticmethod
            def logical_lines(text):
                calls.append(text)
                return cscan.logical_lines(text)

        self.assertEqual(structure_scan.strip_comments("a /* b */ c\n", Spy).split(), ["a", "c"])
        self.assertEqual(calls, ["a /* b */ c\n"])


if __name__ == "__main__":
    unittest.main()
