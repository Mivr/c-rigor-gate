"""#335: `cscan.lex`, the gate's one lexer of C source text (#330), reads a logical line in time linear in its length.

Before, `lex` joined the logical line read so far and searched it with a regular expression at each `<` (is it a header
name?) and at each character after an `r` or a `g` that is not part of a word (is the line `#error` or `#warning`?), so a
line cost the square of its length: 24.5 s for 80 000 characters of `a<a<...`. Now a deterministic automaton of the same
expressions reads each character once.

The change is to the cost only. `FrozenLexer` is `lex` as #330 left it, with its two expressions; the differential tests
check that `lex` returns exactly the same pieces on a table of hard spellings, on generated texts and on every `.c` and
`.h` file of the repository. The frozen copy lives here, not in `gate/rigor_lib`, where `test_directive_lexer.OneLexer`
pins that only `cscan` lexes."""

import ast
import gc
import random
import re
import signal
import time
import unittest

from rigor_lib import cscan
from tests.helpers import GATE_DIR

REPOSITORY = GATE_DIR.parent


class FrozenLexer:
    """`cscan.lex` at 62c4f0c (#330), unchanged but for its names; the helpers this change did not touch are cscan's."""

    HEADER_NAME_BEFORE = re.compile(
        r"(?:%s(?:include|include_next|import|embed|__include_macros|pragma%s(?:GCC|clang)%sdependency)"
        r"|\b__has_(?:include|include_next|embed)%s\()%s$"
        % (cscan._DIRECTIVE_START, cscan.SPACE, cscan.SPACE, cscan.SPACE, cscan.SPACE))
    RAW_DIRECTIVE = re.compile(cscan._DIRECTIVE_START + r"(?:error|warning)$")

    @classmethod
    def piece(cls, chars, index, current):
        char = chars[index][0]
        two = char + (chars[index + 1][0] if index + 1 < len(chars) else "")
        if char == "\n":
            return "newline", index + 1
        if current and current[-1] in "rg" and not (char.isalnum() or char in "_$") \
                and cls.RAW_DIRECTIVE.search("".join(current)):
            return "raw", cscan._line_end(chars, index)
        if two == "//":
            return "comment", cscan._line_end(chars, index)
        if two == "/*":
            end = cscan._comment_end(chars, index)
            return ("open", len(chars)) if end is None else ("comment", end)
        if char == "<" and cls.HEADER_NAME_BEFORE.search("".join(current)):
            end = index
            while end < len(chars) and chars[end][0] not in (">", "\n"):
                end += 1
            return "code", end
        if char in "\"'":
            return "literal", cscan._literal_end(chars, index)
        return "code", index + 1

    @classmethod
    def lex(cls, text):
        chars = cscan._logical_chars(text)
        pieces, current, index = [], [], 0
        while index < len(chars):
            piece = chars[index][0]
            if piece in cscan._PLAIN and not (current and current[-1] in "rg"):
                kind, end = "code", index + 1
            else:
                kind, end = cls.piece(chars, index, current)
                piece = "".join(char for char, _ in chars[index:end])
            if kind in ("comment", "open"):
                piece = "\n" * piece.count("\n")
            if kind == "code" and pieces and pieces[-1][0] == "code":
                pieces[-1][1].append(piece)
            else:
                pieces.append((kind, [piece], chars[index][1]))
            if kind == "newline":
                current = []
            else:
                current.extend(" " if kind in ("comment", "open") else piece)
            index = end
        return [(kind, "".join(parts), line) for kind, parts, line in pieces]


HARD = (
    # splices
    "#\\\ninclude <a/*b>\n/* */\n", "#in\\\nclude <a/*b>\n", "# \\ \t\ninclude <d/*x.h>\n", "#error\\\n /* x\n",
    "#erro\\\nr /*\n*/\n", "e\\\nrror /*\n*/", "int x; \\ \n#include <a/*b>\n", "// a \\\n#include <a/*b>\n*/\n",
    "#include \\\n<a/*b>\n", "#include <a/*b\\\n>\n", "\\\n\\\n\\\n#error /*\n", "#\\\r\ninclude <a/*b>\r\n",
    # trigraphs and digraphs
    "??=include <a/*b>\n", "??=error /* x\n", "#include ??/\n<a/*b>\n", "??(??)??<??>??!??'??-??=??/??\n",
    "#e??/\nrror /*\n*/\n", "%:include <a/*b>\n", "%:%:include <a/*b>\n", "<% %> <: :> %: %:%:\n",
    "%:error /*x\n*/\n", "% :include <a/*b>\n", "%:/**/include <a/*b>\n", "??=??=include <a/*b>\n",
    # a byte order mark, NUL and Unicode spaces
    "\ufeff#include <a/*b>\n", "x\n\ufeff#include <a/*b>\n*/\n", "\ufeff\ufeff#include <a/*b>\n",
    "#\x00include\x00<a/*b>\n", "\x00#error /*\n", "\u00a0#include <a/*b>\n", "#\u3000include\u2003<a/*b>\n",
    "\\u00a0#include <x/*y>\n", "\\U000000A0#error /*\n", "\\u{a0}#include <x/*>\n", "\\N{NO-BREAK SPACE}#include <x/*>\n",
    "#\\N{ < }include <x/*>\n", "\\u{a0#include <x/*>\n*/\n", "#include\\u0020<a/*b>\n", "#include\\u002<a/*b>\n",
    "#include\\U0000002<a/*b>\n", "#pragma\\u0020GCC\\N{x}dependency\\u{20}<a/*b>\n", "#\u0085include <a/*b>\n",
    "#\x1cinclude <a/*b>\n", "#\x0b\x0cinclude <a/*b>\n", "\\N{}#\\u{}error /*\n", "\\N{a\n#include <a/*b>\n",
    # `/*` inside header names, and where `<` opens none
    "#include <a/*b.h>\n/* c */\n", "#  include_next <a//b>\n", "#import <a/*b>\n", "#embed <a/*b>\n",
    "#__include_macros <a/*b>\n", "#pragma GCC dependency <a/*b>\n", "#pragma clang/**/dependency <a/*b>\n",
    "#pragmaGCCdependency<a/*b>\n", "#if __has_include(<a/*b>)\n", "#if __has_include_next ( <a/*b> )\n",
    "#if __has_embed(<a/*b>) && __has_include(<c//d>)\n", "x__has_include(<a/*b>)\n", "\u00e9__has_include(<a/*b>)\n",
    "1__has_include(<a/*b>)\n", "$__has_include(<a/*b>)\n", "(__has_embed(\\u0020<a/*b>\n", "__has_include(\\N{x}<a/*b>\n",
    "__has_include(<a/*b>)\n", "#define H <a/*b>\n*/\n", "#pragma dependency <a/*b>\n*/\n", "#include <a/*b\n*/\n",
    "#include <<a/*b>>\n", "#includes <a/*b>\n*/\n", "#include x <a/*b>\n*/\n", "a < b /* c */ < d\n",
    "#include/**/<a/*b>\n", "#include//x\n<a/*b>\n*/\n", "__has_include_nex(<a/*b>\n*/\n", "#include_nex <a/*b>\n*/",
    # `#error` text
    "#error /* x\n", "#warning 'a\n", "#errors /*\n*/\n", "# /**/ error/*\n*/\n", "#error\"x/*\n", "#error$ /*\n*/\n",
    "#error_ /*\n*/\n", "#error\u00e9/*\n*/\n", "#error\u0661/*\n*/\n", "#warning\\u0020/*\n*/\n", "#error'\n",
    "#error//x\n", "#error/*x*/ /*\n*/\n", "error /*\n*/\n", "r r r g g\n", "#errorr /*\n*/\n", "#warning<a/*b>\n",
    # character literals and string prefixes
    "char c = '\\'';\n", "'a' '\\\\' '\\n' '/*'\n", "u8\"a/*\"\n", "L'\\''\n", "U\"x\" u\"y\" /* */\n",
    "R\"(a/*)\" */\n", "'unterminated\n/* c */\n", "\"a\\\nb/*\"\n", "\"\\\"/*\" */\n", "\"\\\n", "'\\\n/* */",
    "#include \"a/*b\" /* c */\n", "#error \"/*\n*/", "\"a\" \"<\" '<' \"r\" 'g' \"#error\"\n",
    # the shapes of the cost tests
    "a<" * 50, "r " * 50, "g " * 50, "/*" * 50, "\"\\\"" * 50, "??/" * 50, "a\\\n" * 50, "%:" * 50, "#\\N{" + "<" * 50,
    "/* never ends", "", "\n", "\r\n\r", "\\", "?", "??", "??/", "#",
)
# The pieces of generated texts: what the hard table is made of.
PARTS = ("#", "%:", "??=", "??/", "\\\n", "\\ \n", "\\", "\n", "\r\n", "\r", " ", "\t", "\x00", "\u00a0", "\u3000",
         "\ufeff", "\\u00a0", "\\U000000A0", "\\u{a0}", "\\N{NO-BREAK SPACE}", "\\u{", "\\N{", "}", "\\u002", "include",
         "include_next", "import", "embed", "__include_macros", "pragma", "GCC", "clang", "dependency", "error",
         "warning", "errors", "r", "g", "__has_include", "__has_include_next", "__has_embed", "_", "x", "(", ")", "<",
         ">", "/*", "*/", "//", "/", "*", "\"", "'", "u8", "L", "R", "\\\"", "\\'", "??(", "<%", "%>", "<:", "%:%:",
         "\u00e9", "\u0661", "1", "$")


def generated(count, seed):
    chooser = random.Random(seed)
    return ["".join(chooser.choice(PARTS) for _ in range(chooser.randrange(1, 24))) for _ in range(count)]


def repository_sources():
    for path in sorted(REPOSITORY.rglob("*")):
        relative = path.relative_to(REPOSITORY).parts
        if path.suffix in (".c", ".h") and path.is_file() and relative[0] not in ("buck-out", ".git"):
            yield path


class SamePieces(unittest.TestCase):
    """`lex` returns exactly the pieces the #330 lexer returned."""

    def same(self, texts):
        for text in texts:
            with self.subTest(text=text[:200]):
                self.assertEqual(cscan.lex(text), FrozenLexer.lex(text))

    def test_the_hard_spellings(self):
        self.same(HARD)

    def test_generated_texts(self):
        self.same(generated(4000, 335))

    def test_the_repository_sources(self):
        paths = list(repository_sources())
        self.assertGreater(len(paths), 100)
        self.same(path.read_bytes().decode("utf-8", "replace") for path in paths)

    def test_the_table_reaches_both_expressions(self):
        """Some hard spellings are raw text and some header names hold a `/*`."""
        reads = {text: FrozenLexer.lex(text) for text in HARD}
        self.assertTrue(any(kind == "raw" for read in reads.values() for kind, _, _ in read))
        self.assertTrue(any(kind == "code" and "/*" in piece for read in reads.values() for kind, piece, _ in read))


class FrozenStaysHere(unittest.TestCase):
    def test_no_gate_module_imports_the_tests(self):
        """The frozen copy is no second lexer: nothing the gate runs imports the tests or names it."""
        found = set()
        for path in [GATE_DIR / "rigor"] + sorted((GATE_DIR / "rigor_lib").glob("*.py")) \
                + sorted((GATE_DIR / "tools").rglob("*.py")):
            text = path.read_text(encoding="utf-8")
            for node in ast.walk(ast.parse(text)):
                if isinstance(node, ast.Import):
                    names = [alias.name for alias in node.names]
                elif isinstance(node, ast.ImportFrom):
                    names = [node.module or ""]
                else:
                    continue
                found.update(path.name for name in names if name.split(".")[0] == "tests")
            if "FrozenLexer" in text or "test_lexer_cost" in text:
                found.add(path.name)
        self.assertEqual(found, set())


class BoundedAutomaton(unittest.TestCase):
    def test_every_state_it_can_reach_is_under_two_thousand(self):
        """The automaton is built as lines reach its states; one character of each key from every state reaches all
        of them, and there are few: no text makes it grow without bound."""
        line = cscan._Line()
        chars = [chr(code) for code in range(128)] + ["\u00a0", "\u00e9", "\u0301", "\u200d", "\U0001F600"]
        todo, reached = [line.start], {id(line.start)}
        while todo:
            state = todo.pop()
            for char in chars:
                ahead = line.step(state, char)
                if id(ahead) not in reached:
                    reached.add(id(ahead))
                    todo.append(ahead)
        self.assertEqual(len(reached), len(line.states))
        self.assertLess(len(line.states), 2000)


def shape(prefix, unit):
    return lambda size: prefix + unit * ((size - len(prefix)) // len(unit))


PLAIN = shape("", "a+")
# The kinds of #335 (`<`, `r `, `g `) and the other pathological lines: comment starts, escaped quotes, `??/` (a
# backslash), splices, `%:`, `<` inside a braced universal character name of a directive line, `__has_include(`.
SHAPES = (("a<", shape("", "a<")), ("r ", shape("", "r ")), ("g ", shape("", "g ")), ("/*", shape("", "/*")),
          ("\"\\\"", shape("", "\"\\\"")), ("??/", shape("", "??/")), ("a\\\\n", shape("", "a\\\n")),
          ("%:", shape("", "%:")), ("#\\N{<", shape("#\\N{", "<")), ("__has_include(", shape("", "__has_include(")),
          ("#error r", shape("#error", " r")))


class Stopped(Exception):
    pass


def cost(text, runs=3):
    """The least processor time of `runs` lexes of `text`. Processor time, not elapsed time: the unit tests run in
    parallel. Without the cycle collector: its passes are not the lexer's cost."""
    best = None
    gc.disable()
    try:
        for _ in range(runs):
            start = time.process_time()
            cscan.lex(text)
            elapsed = time.process_time() - start
            best = elapsed if best is None else min(best, elapsed)
    finally:
        gc.enable()
    return best


def within(text, seconds, runs=2):
    """Whether one of `runs` lexes of `text` takes at most `seconds` of processor time (each is stopped after that)."""
    def stop(signum, frame):
        raise Stopped()
    previous = signal.signal(signal.SIGPROF, stop)
    gc.disable()
    try:
        for _ in range(runs):
            signal.setitimer(signal.ITIMER_PROF, seconds)
            try:
                cscan.lex(text)
                return True
            except Stopped:
                pass
            finally:
                signal.setitimer(signal.ITIMER_PROF, 0)
        return False
    finally:
        gc.enable()
        signal.signal(signal.SIGPROF, previous)


class LinearCost(unittest.TestCase):
    def test_eight_times_the_line_costs_at_most_three_per_doubling(self):
        """80 000 characters cost at most 27 times 10 000 (3 per doubling; linear is 8, a square 64)."""
        for name, text_of in SHAPES:
            with self.subTest(shape=name):
                short = cost(text_of(10_000))
                self.assertTrue(within(text_of(80_000), 27 * short), (name, short))

    def test_a_line_of_200_000_characters_costs_at_most_ten_plain_ones(self):
        plain = cost(PLAIN(200_000), runs=2)
        for name, text_of in SHAPES:
            with self.subTest(shape=name):
                self.assertTrue(within(text_of(200_000), 10 * plain), (name, plain))


if __name__ == "__main__":
    unittest.main()
