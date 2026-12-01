"""Fact scanner. Runs inside a Buck2 action on RE (`rules/facts.bzl`), Python 3.8+ stdlib only.

    python3 -I -B cscan.py --label L --kind K [--dep D]... [--system-lib L]... --nm NM [--system-root R]... [--vendor-marker M]...
                           [--gate-marker M]... [--gate-header H]... [--reserved-prefixes F] --gate-cell CELL --product-cell CELL
                           --product-root DIR
                           [--unit NAME PREPROCESSED OBJECT]... [--inert NAME INERT]... --out FILE

It reports facts, never verdicts (the decision is `rigor facts`):
  * from each `clang -E` output (real compile flags, comments gone, macros expanded, line
    splices joined, tokens pasted): every `#pragma` line, every watched identifier (WATCHED_IDENTIFIERS
    and every identifier with a WATCHED_PREFIXES prefix: the compiler builtins), and every identifier
    inside `__attribute__((...))` / `[[...]]`;
  * every identifier fact says whether its file is the gate's own (`gate`: a file of the action's real output root,
    `buck-out/<version>` as `--out` shows it (`OutputRoot`, #317), under a cell other than the product's (`--product-cell`,
    the cell of the target the rule scans, #361), as the compiler read it; the same notion `mutate/gen.py` calls "a header
    of another cell");
  * the label and the deps are written as the decisions read them (`bind_label`, #317, #324): a gate-owned target of
    `GATE_TARGETS` or `GATE_LIBRARIES` is `gate//...` only when it is in the cell the rule resolved the gate to
    (`--gate-cell`), and a label without a cell is one of `--product-cell`;
  * the guards (T131): every call of `rigor_require` in product text (file, line, enclosing function), and, as
    identifier facts, every other use of that name in product text (a declaration, a definition, an address) and
    every product `#define`/`#undef` of it: the name is reserved (docs/require.md);
  * from each object: the defined, weak/indirect-defined and undefined external symbols (llvm-nm).
Text that comes from a system header (a file under a --system-root) is skipped: those are the
pinned toolchain's own headers, which are full of `__asm__` and attributes. A product reaches code in
them only by naming it, and can change them only through macros, so (T014):
  * a product use of a function (or initialised object) defined in toolchain text is charged with
    every watched identifier its body reaches, at the place of the use (`ToolchainCode`);
  * a product `#define`/`#undef` of a reserved identifier, a keyword or a macro the toolchain defines,
    and a toolchain header entered inside a product brace, are reported (as identifier facts named
    `#define X`, `#undef X`, `#include <h>`: the facts schema has no other place for them);
  * so is a `#define`/`#undef` of the include guard of one of the gate's own headers (#320) anywhere but in that header:
    defined first, it skips the header's whole text (`rt/platform.h`'s asserts) while the include still looks read. The
    guards are read from the header files the gate's libraries export (`--gate-header`, `rules/facts.bzl`);
  * and (#325) a `#define`/`#undef` of a name the unit's toolchain text declares (`FileScopeNames`: a typedef, a
    function, an object, an enumerator), or of a name the text of a gate header the unit read uses (`header_names`,
    read from the `--gate-header` file; after the header only what it still changes, `header_late_names`):
    `#define uint16_t uint8_t`, `#define memcpy my_copy`, `#define size_t uintptr_t` before `rt/platform.h`;
  * and (#332) a `#define`/`#undef` of a name with a reserved prefix of a gate-owned third-party library
    (`--reserved-prefixes`, `third_party/RESERVED_PREFIXES`, and its upper-case spelling), and a `#define` still defined
    when a toolchain or vendored header is entered whose source text uses its name (`EnteredHeaders`, read from the
    files the action has as inputs): defined before the include, it renamed that text, so the names above miss it;
  * and (#340) such a `#define` of a name the header's text spells in the unit's second preprocessor run, where no
    product macro expands (`--inert`, `facts_inert.py`), and not in the first: a name the header builds with `##`.
"""

import argparse
import json
import os
import re
import subprocess
import sys

SCHEMA = 1

# Identifiers reported wherever they occur outside strings and system headers.
WATCHED_IDENTIFIERS = (
    "asm", "__asm", "__asm__",
    "_Pragma", "__pragma",
    # alloca under every spelling (the builtin itself has the `__builtin_` prefix).
    "alloca", "__alloca", "_alloca",
    # Builtins of the pinned clang (19.1.7, -std=c17, x86-64) without a family prefix that are not C
    # library functions (calls to those keep their symbol, which the `symbols` gate judges). Found by
    # asking `__has_builtin` about every identifier in the clang binary (docs/product-checks.md).
    "__arithmetic_fence", "__rdtsc", "__xray_customevent", "__xray_typedevent",
    "_mm_clflush", "_mm_getcsr", "_mm_lfence", "_mm_mfence", "_mm_pause", "_mm_prefetch",
    "_mm_setcsr", "_mm_sfence",
)
# Every identifier with one of these prefixes is a compiler builtin: reported, and default-deny.
WATCHED_PREFIXES = (
    "__builtin_", "__sync_", "__atomic_", "__c11_atomic_", "__opencl_atomic_", "__hip_atomic_",
    "__scoped_atomic_",
)
# Names a product must not define or undefine besides reserved identifiers (C17 7.1.2p4, 7.1.3).
KEYWORDS = frozenset("""
    auto break case char const continue default do double else enum extern float for goto if inline
    int long register restrict return short signed sizeof static struct switch typedef union unsigned
    void volatile while
""".split())
# Language extensions and declaration-level UB carriers (T045, `guarded-feature`): reported, in product text only, as
# identifier facts wherever they occur. `[static` is the fact for `static` directly after a `[` (an array parameter
# `int a[static 4]`). The semantic gate decides; `semantic_table.GUARDED_KEYWORDS` must name the same words.
EXTENSION_KEYWORDS = (
    "register", "restrict", "__restrict", "__restrict__", "_Noreturn",
    "typeof", "__typeof", "__typeof__", "__auto_type",
)
STATIC_BRACKET = "[static"
ATTRIBUTE_INTRODUCERS = ("__attribute__", "__attribute")
# nm types of defined symbols that are weak, indirect (ifunc) or unique.
WEAK_DEFINED_TYPES = ("W", "V", "i", "I", "u")
UNDEFINED_TYPES = ("U", "w", "v")
# nm classes of defined external objects in writable storage: data, bss, small data, common (T033).
# Read-only data (`R`) and code (`T`) are not.
MUTABLE_TYPES = ("D", "B", "G", "S", "C")
# The objects are position independent, so a `const` table of addresses is in `.data.rel.ro` and nm says `D`.
# The linker makes that section read-only, so `read_relro` finds those names and they are not mutable.
RELRO_PREFIXES = (".data.rel.ro", ".tdata.rel.ro")

# Static data facts (T089): every defined object, local or external, with its size and section class.
# The class comes from the section name that `llvm-nm --format=sysv` prints, never from the nm letter
# (which cannot tell `.data.rel.ro` from `.data`, nor thread-local data from plain data).
DATA_TYPES = ("OBJECT", "TLS")
DATA_SECTIONS = (  # (prefix, class); the first match wins, so `.data.rel.ro` is tried before `.data`
    (".tdata.rel.ro", "ro"), (".tdata", "tls"), (".tbss", "tls"),
    (".data.rel.ro", "ro"), (".rodata", "ro"), (".lrodata", "ro"),
    (".data", "data"), (".sdata", "data"), (".ldata", "data"),
    (".bss", "bss"), (".sbss", "bss"), (".lbss", "bss"), ("*COM*", "bss"),
)

_TOKEN = re.compile(r"""
    (?P<space>\s+)
  | (?P<string>(?:u8|u|U|L)?"(?:[^"\\\n]|\\.)*")
  | (?P<char>(?:u8|u|U|L)?'(?:[^'\\\n]|\\.)*')
  | (?P<ident>[A-Za-z_][A-Za-z_0-9]*)
  | (?P<number>\.?[0-9](?:[eEpP][+-]|[A-Za-z0-9_.])*)
  | (?P<punct>%:%:|<%|%>|<:|:>|%:|.)
""", re.X | re.S)
_DIGRAPHS = {"<%": "{", "%>": "}", "<:": "[", ":>": "]", "%:": "#", "%:%:": "##"}
_VOLATILE_SEGMENT = re.compile(r"^[0-9a-f]{16}$")

# The guard primitive of `gate//rt:require` (T128/T131): a product may only call it.
GUARD_NAME = "rigor_require"
# What may stand before a call of it: the end of a statement, a block, a condition or a label; `else`/`do`.
CALL_PREVIOUS = frozenset((";", "{", "}", ")", ":", "else", "do"))
# Buck2 output layout `buck-out/<version>/{gen,art}/<cell>/...`. The product's cell is never a constant (#361): every
# decision takes the cell of the target the rule scans (`--product-cell`).
OUTPUT_DIR = "buck-out"
OUTPUT_KINDS = ("gen", "art")
DEFAULT_VERSION = "v2"
# Gate-owned targets whose label the decisions match exactly (`facts_rt.LABELS`: `rt:require`, T128; `rt:conv`, T069), as
# `package:name`. A label of one of them is written with the gate's canonical cell name only when the target really is in
# the gate's cell.
GATE_TARGETS = ("rt:require", "rt:conv")
# The other gate-owned targets a product's facts name (#324): the test runtime and the perf harness (`ctest/BUCK`) and the
# vendored libraries (`third_party/ALLOWED_LABELS`, `third_party/ALLOWED_TEST_LABELS`), bound the same way. A test pins
# both lists to those files.
GATE_LIBRARIES = ("ctest:ctest", "ctest:perf", "third_party/lvgl:lvgl", "third_party/mbedtls:mbedtls",
                  "third_party/tls_peer:tls_peer")
GATE_SPELLING = "gate"


def display_file(path):
    """A path with Buck's configuration hashes removed, so findings do not depend on them."""
    if "/buck-headers/" in path:
        return path.split("/buck-headers/", 1)[1]
    return "/".join("~" if _VOLATILE_SEGMENT.match(part) else part for part in path.split("/"))


class OutputRoot:
    """Where Buck2 really puts the outputs of this action: `buck-out/<version>` of the project root, the action's working
    directory (#317). The version comes from the action's own output path (`--out`, which Buck2 writes relative to the
    project root), never from a search for `buck-out` in another path. A path is in the output tree only when it starts
    with this root: relative, or absolute below the working directory (as given and as it resolves). A `buck-out` segment
    anywhere else, earlier or later, is a plain directory name."""

    def __init__(self, version=DEFAULT_VERSION, base=None, absolute=True):
        if not version or "/" in version or version in (".", ".."):
            raise ValueError("bad Buck2 output version %r" % (version,))
        if base is None:
            raise ValueError("an output root needs its base: `of_working_directory` inside the action (#403)")
        self.version = version
        relative = (OUTPUT_DIR, version)
        self.base = base if absolute else None   # the action's working directory, which `ProductRoot` shares
        prefixes = {relative}
        for real in ((os.path.normpath(base), os.path.realpath(base)) if absolute else ()):
            if os.path.isabs(real):
                prefixes.add((("",) if real == "/" else tuple(real.split("/"))) + relative)
        self.prefixes = sorted(prefixes, key=len, reverse=True)

    @classmethod
    def of_working_directory(cls, version=DEFAULT_VERSION):
        """The root of the action this process is (#317): its working directory is the project root. The only reader of
        the working directory here; the decisions outside the action never call it (#403)."""
        return cls(version, os.getcwd())

    @classmethod
    def relative_only(cls, version=DEFAULT_VERSION):
        """The root as a process that is not the action sees it (`mutants_gate` on the grading host, #324): it does not
        know the action's working directory, so only a path relative to it (how Buck2 hands the compiler its inputs) can
        be in the output tree. An absolute path never is, whatever `buck-out` segments it has."""
        return cls(version, base="", absolute=False)

    @classmethod
    def of_output(cls, out, base=None):
        """The root of the output path `out` that Buck2 gave the action (`buck-out/<version>/<kind>/...`, relative)."""
        parts = os.path.normpath(out).split("/")
        if os.path.isabs(out) or len(parts) < 4 or parts[0] != OUTPUT_DIR or parts[2] not in OUTPUT_KINDS:
            raise ValueError("not a Buck2 output path: %r" % (out,))
        return cls(parts[1], base) if base is not None else cls.of_working_directory(parts[1])

    def tree(self, path):
        """(kind, cell, the components after the cell) of `<root>/{gen,art}/<cell>/...`, or None when `path` does not
        start with the root or has no such layout. The one path walk: every decision "is this the gate's file" starts
        here."""
        parts = tuple(os.path.normpath(path).split("/"))
        for prefix in self.prefixes:
            if parts[:len(prefix)] == prefix:
                rest = parts[len(prefix):]
                if len(rest) >= 3 and rest[0] in OUTPUT_KINDS:
                    return rest[0], rest[1], list(rest[2:])
                return None
        return None


def _root(root):
    return OutputRoot.of_working_directory() if root is None else root


def output_tree(path, root=None):
    """`OutputRoot.tree` of `path` (the default root: `buck-out/v2` of the working directory)."""
    return _root(root).tree(path)


def vendor_tail(path, markers, root=None):
    """The part of `path` after the vendor marker (`mbedtls/ssl.h` for `/art/gate/third_party/`), or None. A file
    is gate third-party code only when its output tree starts, right after the root, with the marker. A
    fragment anywhere deeper (a product directory `x/art/gate/third_party/`) is the product's."""
    tree = output_tree(path, root)
    if tree is None:
        return None
    kind, cell, tail = tree
    start = "/" + "/".join((kind, cell) + tuple(tail)) + "/"
    for marker in markers:
        if start.startswith(marker):
            return start[len(marker):]
    return None


def is_gate_path(path, product_cell, markers=(), root=None):
    """True when the compiler read `path` from the gate's output tree: a cell other than `product_cell` (the cell of the
    target being scanned, #361), or (the gate being the product's cell: its own selftests) a tree that starts, right after
    the output kind, with one of `markers` (`/<cell>/<package>/__<name>__/`). A marker is never matched anywhere else in
    the path, and an unrecognised layout is the product's."""
    if not product_cell:
        raise ValueError("no product cell")
    tree = output_tree(path, root)
    if tree is None:
        return False
    _, cell, tail = tree
    if cell != product_cell:
        return True
    start = "/" + cell + "/" + "/".join(tail) + "/"
    return any(start.startswith(marker) for marker in markers)


class PathRefused(ValueError):
    """A path an action was handed that is no source of the scanned target's cell (`ProductRoot.relative`, #402). It is
    never passed through: the scan stops."""


class ProductRoot:
    """The directory of the scanned target's cell (#402), relative to the action's real project root (the action's
    working directory), as Buck2 renders `ctx.label.cell_root` for the action: `.` for a cell at the project root (the
    gate's own selftests), `./<cell>` (or the bare `<cell>`) for the product of a grading tree, which lies at `<cell>/` beside the gate-owned
    scaffold root cell (`grade_tree.generated_buckconfig`). Any other directory, a cell named otherwise among them, is
    refused when the scanner starts.

    Buck2 hands the compiler a source of a cell in a subdirectory by its path from the project root
    (`product/core/core.c`). `relative` is the one place that turns such a path into the product-relative path every fact,
    finding, function key and policy writes (`core/core.c`), so no result depends on where the cell lies. Every reader
    (`cscan`, `facts_modes`, `facts_inert`, `structure_scan`, `mutate/gen.py`) takes it from here."""

    def __init__(self, rendered, cell, base=None):
        if not cell:
            raise ValueError("no product cell")
        parts = rendered.split("/") if isinstance(rendered, str) else [None]
        if parts[:1] == ["."]:
            parts = parts[1:]
        if parts not in ([], [cell]):
            raise ValueError("the cell root %r is neither the project root nor the directory of the cell %r"
                             % (rendered, cell))
        self.parts = tuple(parts)
        self.cell = cell
        # The project root as an absolute path, as given and as it resolves (`OutputRoot`): a compiler may name a file of
        # the working directory absolutely; the path is then read from that root. Only an action knows it (its
        # `OutputRoot.base`, #403); without it no absolute path is the cell's.
        self.bases = sorted({os.path.normpath(base), os.path.realpath(base)} - {"/"}, key=len, reverse=True) \
            if base else []

    def holds(self, path):
        """True when `path` is relative and begins with exactly the segment of the cell's directory, the paths `relative`
        takes that directory off; always False for a cell at the project root, whose paths carry none. A reader of free
        text that may also name other files (a fuzz report's frame) maps only these and keeps any other path as written."""
        return bool(self.parts) and isinstance(path, str) and not path.startswith("/") \
            and tuple(path.split("/")[:len(self.parts)]) == self.parts

    def relative(self, path):
        """`path`, relative to the action's working directory (or absolute below it), without the cell's directory: an
        exact match of the leading segment `<cell>` (nothing for a cell at the project root), never a substring and never
        a segment found later in the path. Refused (`PathRefused`), never passed through: an absolute path outside the
        working directory, a path that does not start with exactly that segment, and a rest that is empty, leaves the
        cell (`..`) or starts in Buck2's output directory. The rest is returned as the compiler spelled it
        (`core/../util/util.h` stays so, as it did with the product at the root)."""
        if not isinstance(path, str) or not path or "\0" in path:
            raise PathRefused("not a path: %r" % (path,))
        if path.startswith("/"):
            inside = next((path[len(base) + 1:] for base in self.bases if path.startswith(base + "/")), None)
            if not inside:
                raise PathRefused("%s is outside the working directory, no source of the cell %r" % (path, self.cell))
            path = inside
        parts = path.split("/")
        if tuple(parts[:len(self.parts)]) != self.parts:
            raise PathRefused("%s is not under %s/, the directory of the cell %r"
                              % (path, "/".join(self.parts), self.cell))
        rest = "/".join(parts[len(self.parts):])
        normal = os.path.normpath(rest) if rest else ""
        if normal in ("", ".", "..") or normal.startswith(("../", "/")) or normal.split("/")[0] == OUTPUT_DIR:
            raise PathRefused("%s is no source of the cell %r" % (path, self.cell))
        return rest


def bind_label(label, gate_cell, product_cell):
    """The label as the decisions read it (#317, #324). `gate_cell` is the cell the gate's rule resolved its own targets to
    (`root` when the gate is the root cell, its selftests; `gate` in a product grade); `product_cell` is the cell of a
    label written without one (the rules write the scanned target's own cell so, #361), or None when the rule writes every
    label with its cell (`rules/third_party.bzl`). A label of `GATE_TARGETS` or `GATE_LIBRARIES` is written
    `gate//<package>:<name>` only when its cell is that cell; any other label, a product's `//rt:require`, `//ctest:ctest`
    or `//ctest:x` in a product grade among them, is returned as it is."""
    cell, sep, rest = label.partition("//")
    if not gate_cell or not sep:
        return label
    if (cell or product_cell) == gate_cell and (rest in GATE_TARGETS or rest in GATE_LIBRARIES):
        return GATE_SPELLING + "//" + rest
    return label


def is_gate_label(label):
    """True when the label is a target of the gate's cell as the decisions read it: written by `bind_label` (a gate-owned
    target of the cell the gate's rule resolved its own targets to) or printed by Buck2 with the cell `gate` (a product
    grade). The one label rule "is this the gate's" (#324); a product's `//ctest:x` or `//third_party/x:y` is never the
    gate's, whatever the gate's cell."""
    return label.startswith(GATE_SPELLING + "//")


# Translation phases 1 and 2 (C17 5.1.1.2): the trigraphs (`-std=c17` honours them) and the line splices (clang also
# splices a backslash that only horizontal white space separates from the newline).
_TRIGRAPHS = {"=": "#", "/": "\\", "'": "^", "(": "[", ")": "]", "!": "|", "<": "{", ">": "}", "-": "~"}
_SPLICE_SPACE = " \t\v\f"


def _logical_chars(text):
    """[(char, physical line)] of `text` after phases 1 and 2 (clang skips a UTF-8 byte order mark that starts the file)."""
    text = text[1:] if text.startswith("\ufeff") else text
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    chars, line, index = [], 1, 0
    while index < len(text):
        char = text[index]
        if text.startswith("??", index) and text[index + 2:index + 3] in _TRIGRAPHS:
            char, index = _TRIGRAPHS[text[index + 2]], index + 3
        else:
            index += 1
        chars.append((char, line))
        line += char == "\n"
    out, index = [], 0
    while index < len(chars):
        if chars[index][0] == "\\":
            ahead = index + 1
            while ahead < len(chars) and chars[ahead][0] in _SPLICE_SPACE:
                ahead += 1
            if ahead < len(chars) and chars[ahead][0] == "\n":
                index = ahead + 1
                continue
        out.append(chars[index])
        index += 1
    return out


# Horizontal white space as clang lexes it: also a NUL byte and the Unicode spaces it treats as white space, written or as a
# universal character name (each with a warning only, #327). Wider than clang is safe here: a marker is refused, a header
# name or a raw line opens no comment, and a guard spelled with any universal character name is no guard. Python's `\s`
# lacks U+180E (not white space since Unicode 6.3), which clang 19 to 22 still skip (#334).
_ONE_BLANK = r"[^\S\n]|[\x00\u180e]"
_BLANK = r"(?:" + _ONE_BLANK + r"|\\(?:u[0-9A-Fa-f]{4}|U[0-9A-Fa-f]{8}|[uN]\{[^}\n]*\}))"
SPACE = _BLANK + "*"
_BLANKS = re.compile(_BLANK + "+")


def _directive_start(output=False):
    """The start of a directive line, up to its name. In real source text (#327): `SPACE`, `#` or `%:`, `SPACE`. In the
    compiler's `-E` output (`output`), which has been through phases 1 to 3, the start of a line marker as clang writes
    its own (#330): `# ` at the start of the line, and nothing wider."""
    if output:
        return "^# "
    return "^" + SPACE + "(?:#|%:)" + SPACE


_DIRECTIVE_START = _directive_start()
_DIRECTIVE = re.compile(_DIRECTIVE_START)
# The directives the fact scanner reads in the compiler's `-E` output. A line marker only as clang writes its own (a
# wider reading would follow one the compiler did not write). A definition the compile command keeps (-dD; its body only
# matters when expanded, and the expansion is what the rest of the text shows) or a pragma by the source rule: clang -E
# writes a directive after a Unicode space, a universal character name or `%:` there unprocessed, as text, and the
# compile honours it (#330, measured with clang 19, 21 and 22).
_MARKER = re.compile(_directive_start(output=True) + r'([0-9]+) "((?:[^"\\]|\\.)*)"((?: [0-9]+)*)$')
_DEFINITION = re.compile(_DIRECTIVE_START + r"(define|undef)\b%s([A-Za-z_][A-Za-z_0-9]*)?(.*)$" % SPACE, re.S)
_PRAGMA = re.compile(_DIRECTIVE_START + r"pragma\b(.*)$")


_BLANK_CHAR = re.compile(_ONE_BLANK)
_WORD_CHAR = re.compile(r"\w")


class _Automaton:
    """A nondeterministic automaton of the parts below: each state has its moves (a test of the key, the next state) and
    the states it reaches reading nothing."""

    def __init__(self):
        self.moves, self.free, self.named = [], [], set()

    def state(self):
        self.moves.append([])
        self.free.append([])
        return len(self.moves) - 1

    def reached(self, states):
        found, todo = set(states), list(states)
        while todo:
            for state in self.free[todo.pop()]:
                if state not in found:
                    found.add(state)
                    todo.append(state)
        return frozenset(found)


def _test(test):
    def part(automaton, start):
        end = automaton.state()
        automaton.moves[start].append((test, end))
        return end
    return part


def _char(wanted):
    def part(automaton, start):
        automaton.named.add(wanted)
        return _test(lambda key: key[0] == wanted)(automaton, start)
    return part


def _sequence(*parts):
    def part(automaton, start):
        for each in parts:
            start = each(automaton, start)
        return start
    return part


def _text(word):
    return _sequence(*map(_char, word))


def _either(*parts):
    def part(automaton, start):
        end = automaton.state()
        for each in parts:
            automaton.free[each(automaton, start)].append(end)
        return end
    return part


def _repeated(inner):
    def part(automaton, start):
        loop = automaton.state()
        automaton.free[start].append(loop)
        automaton.free[inner(automaton, loop)].append(loop)
        return loop
    return part


def _line_parts():
    """(raw, header after a directive, header after `__has_...(`) as parts; the first two start the line."""
    hex_digit = _test(lambda key: key[2])
    braced = _sequence(_char("\\"), _either(_char("u"), _char("N")), _char("{"),
                       _repeated(_test(lambda key: key[0] not in ("}", "\n"))), _char("}"))
    space = _repeated(_either(_test(lambda key: key[1]), _sequence(_text("\\u"), *[hex_digit] * 4),
                              _sequence(_text("\\U"), *[hex_digit] * 8), braced))
    start = _sequence(space, _either(_text("#"), _text("%:")), space)
    names = _either(*map(_text, ("include", "include_next", "import", "embed", "__include_macros")),
                    _sequence(_text("pragma"), space, _either(_text("GCC"), _text("clang")), space, _text("dependency")))
    has = _sequence(_text("__has_"), _either(*map(_text, ("include", "include_next", "embed"))), space, _text("("))
    return (_sequence(start, _either(_text("error"), _text("warning"))), _sequence(start, names, space),
            _sequence(has, space))


def _key_of(char, named):
    return (char if char in named else None, bool(_BLANK_CHAR.match(char)), char in "0123456789abcdefABCDEF",
            bool(_WORD_CHAR.match(char)))


class _State:
    """A state of `_Line`: the states of the nondeterministic automaton it stands for, whether the line read is
    `#error` or `#warning` text (`raw`) and whether a `<` after it starts a header name (`header`), and the states it
    has gone to, by key and by character."""

    def __init__(self, states, raw, header):
        self.states, self.raw, self.header, self.by_key, self.by_char = states, raw, header, {}, {}


class _Line:
    """What `lex` asks of the logical line read so far (#335): whether it is `SPACE`, `#` or `%:`, `SPACE` and `error` or
    `warning`, whose rest is raw text, in which nothing starts a comment or a literal; and whether a `<` after it starts
    a header name (C17 6.4.7), in which `/*` and `//` start no comment: after the include directives, `#embed`,
    `#pragma GCC dependency` (also `clang`), or `__has_include`, `__has_include_next` or `__has_embed` at the start of a
    word, `SPACE` and `(`, each then `SPACE`. Searching the line again at each `<` cost its square; this deterministic
    automaton of the same expressions reads each character once. It is built as lines reach its states, and reads keys:
    the character if the expressions name it, whether it is a `_BLANK` character, a hex digit, a word character (after
    which `__has_` starts no word)."""

    def __init__(self):
        self.automaton = automaton = _Automaton()
        line, word = automaton.state(), automaton.state()
        raw_part, directive_part, has_part = _line_parts()
        self.ends = raw_part(automaton, line), directive_part(automaton, line), has_part(automaton, word)
        self.named = frozenset(automaton.named)
        self.word = automaton.reached([word])
        self.keys, self.key_list, self.states = {}, [], {}
        self.by_char = {char: self.key(char) for char in self.named | {chr(code) for code in range(128)}}
        self.start = self.state(automaton.reached([line]) | self.word)

    def key(self, char):
        key = _key_of(char, self.named)
        if key not in self.keys:
            self.keys[key] = len(self.key_list)
            self.key_list.append(key)
        return self.keys[key]

    def state(self, states):
        found = self.states.get(states)
        if found is None:
            raw, directive, has = self.ends
            found = self.states[states] = _State(states, raw in states, directive in states or has in states)
        return found

    def step(self, state, char):
        key = self.by_char.get(char)
        key = self.key(char) if key is None else key
        found = state.by_key.get(key)
        if found is None:
            read = self.key_list[key]
            ahead = self.automaton.reached([end for each in state.states
                                            for test, end in self.automaton.moves[each] if test(read)])
            found = state.by_key[key] = self.state(ahead if read[3] else ahead | self.word)
        if char in self.by_char:
            state.by_char[char] = found
        return found

    def after(self, state, text):
        """The state of the line after it reads `text`."""
        for char in text:
            found = state.by_char.get(char)
            state = self.step(state, char) if found is None else found
        return state


_LINES = _Line()


class LexError(ValueError):
    """Source text clang refuses to lex: a block comment that never ends."""


def _line_end(chars, index):
    while index < len(chars) and chars[index][0] != "\n":
        index += 1
    return index


def _literal_end(chars, index):
    """Index after the string or character literal that starts at `index` (the end of its line if it never closes)."""
    quote, index = chars[index][0], index + 1
    while index < len(chars) and chars[index][0] not in (quote, "\n"):
        index += 2 if chars[index][0] == "\\" and index + 1 < len(chars) and chars[index + 1][0] != "\n" else 1
    return index + 1 if index < len(chars) and chars[index][0] == quote else index


def _comment_end(chars, index):
    """Index after the block comment that starts at `index`, or None when it never ends."""
    end = index + 2
    while end + 1 < len(chars) and chars[end][0] + chars[end + 1][0] != "*/":
        end += 1
    return end + 2 if end + 1 < len(chars) else None


_PLAIN = frozenset(chr(code) for code in range(128)) - frozenset("\n/<\"'")   # each one code, whatever came before


def _piece(chars, index, state, last):
    """(kind, end) of the piece of `chars` that starts at `index`; `state` is the state of the logical line before it
    (`_State`), `last` its last character."""
    char = chars[index][0]
    two = char + (chars[index + 1][0] if index + 1 < len(chars) else "")
    if char == "\n":
        return "newline", index + 1
    if last in ("r", "g") and not (char.isalnum() or char in "_$") and state.raw:
        return "raw", _line_end(chars, index)
    if two == "//":
        return "comment", _line_end(chars, index)
    if two == "/*":
        end = _comment_end(chars, index)
        return ("open", len(chars)) if end is None else ("comment", end)
    if char == "<" and state.header:   # a header name: no comment inside
        end = index
        while end < len(chars) and chars[end][0] not in (">", "\n"):
            end += 1
        return "code", end
    if char in "\"'":
        return "literal", _literal_end(chars, index)
    return "code", index + 1


def lex(text):
    """The one lexer of C source text (#330): translation phases 1 to 3 as clang 22 does them, as pieces `(kind, text,
    physical line of its start)`, in order. `code` is text outside comments and literals (a header name is code: nothing
    in it opens a comment); `raw` the rest of the line of an `#error` or `#warning` (nothing in it opens a comment or a
    literal); `literal` a string or character literal with its quotes (it ends at its quote or at the end of its line);
    `comment` one comment, whose text is the new-lines it held (phase 3 makes it one space; a reader that keeps line
    numbers keeps them); `open` a block comment that never ends (to the end of the text); `newline` the end of a logical
    line. A reader of the compiler's `-E` output reads no pieces: there the compiler has done phases 1 to 3
    (`_directive_start`)."""
    chars = _logical_chars(text)
    pieces, state, last, index = [], _LINES.start, "", 0
    while index < len(chars):
        piece = chars[index][0]
        if piece in _PLAIN and last not in ("r", "g"):
            kind, end = "code", index + 1
        else:
            kind, end = _piece(chars, index, state, last)
            piece = "".join(char for char, _ in chars[index:end])
        if kind in ("comment", "open"):
            piece = "\n" * piece.count("\n")
        if kind == "code" and pieces and pieces[-1][0] == "code":
            pieces[-1][1].append(piece)
        else:
            pieces.append((kind, [piece], chars[index][1]))
        if kind == "newline":
            state, last = _LINES.start, ""
        else:
            read = " " if kind in ("comment", "open") else piece
            known = state.by_char.get(read)
            state, last = _LINES.after(state, read) if known is None else known, read[-1:] or last
        index = end
    return [(kind, "".join(parts), line) for kind, parts, line in pieces]


def logical_lines(text):
    """[(physical line of its start, text)] of the logical lines of real source text after phase 3 (`lex`): a comment is
    one space, so a block comment across lines joins them. A block comment that never ends is an error, as for clang
    (`LexError`)."""
    lines, current, start = [], [], None
    for kind, piece, line in lex(text):
        if kind == "open":
            raise LexError("line %d: a block comment that never ends" % line)
        start = line if start is None else start
        if kind == "newline":
            lines.append((start, "".join(current)))
            current, start = [], None
        else:
            current.append(" " if kind == "comment" else piece)
    if current:
        lines.append((start, "".join(current)))
    return lines


def directive_text(logical):
    """The text after the `#` (or `%:`) of a logical line that is a directive, or None: what clang reads as one."""
    start = _DIRECTIVE.match(logical)
    return None if start is None else logical[start.end():]


_GNU_MARKER = re.compile(_DIRECTIVE_START + r"[0-9]")


def _line_markers(lines):
    return [line for line, logical in lines if _GNU_MARKER.match(logical)]


def source_line_markers(text):
    """The physical lines of every GNU line marker directive (`# N "file" [flags]`, also spelled `%:` or `??=`, spliced, or
    with comments around the `#`) in the real text of a file the compiler read (#324). Only the compiler writes those, into
    its own output: in a source file one can say "entering a file" (flag 1) for a path the compiler never entered, so a
    scanner that sees one refuses the unit. A marker inside a skipped `#if 0` group is refused as well (fail closed)."""
    return _line_markers(logical_lines(text))


_DIRECTIVE_HEAD = re.compile("^(" + SPACE + ")(?:#|%:)(" + SPACE + ")[A-Za-z_0-9]*(" + SPACE + ")")
_PLAIN_BLANKS = frozenset(" \t\f\v")


def _foreign_blank(head):
    return head is not None and not set("".join(head.groups())) <= _PLAIN_BLANKS


def _unicode_directives(lines):
    return [line for line, logical in lines if _foreign_blank(_DIRECTIVE_HEAD.match(logical))]


SOURCE_RULES = (
    ("line-marker", _line_markers, "a GNU line marker: only the compiler writes one"),
    ("unicode-directive", _unicode_directives,
     "a directive after Unicode white space or a universal character name: the compile honours it, clang -E does "
     "not"),
)


def source_refusals(text):
    """[(physical line, rule name, why)] of every rule of `SOURCE_RULES` that refuses the real text of a product file, in
    line order, whatever build mode compiles the file (#331). Each rule is a name, the function that gives the physical
    lines it refuses among the file's `logical_lines`, and why. The text is lexed once; a block comment that never ends
    is `LexError`, as for clang."""
    lines = logical_lines(text)
    return sorted((line, name, why) for name, rule, why in SOURCE_RULES for line in rule(lines))


_IDENT_TEXT = r"[A-Za-z_][A-Za-z_0-9]*"
_GUARD_TEST = re.compile(r"ifndef[ \t]+(%s)|if[ \t]*![ \t]*defined[ \t]*(?:\([ \t]*(%s)[ \t]*\)|[ \t]+(%s))"
                         % (_IDENT_TEXT, _IDENT_TEXT, _IDENT_TEXT))
_GUARD_DEFINE = re.compile(r"define[ \t]+(%s)(?:[ \t].*)?" % _IDENT_TEXT)


def header_directives(text):
    """The preprocessing directives of a header's source text (`logical_lines`), in order, without the `#`, each run of
    white space one space (phase 3 may fold them)."""
    found = (directive_text(logical) for _, logical in logical_lines(text))
    return [_BLANKS.sub(" ", body).strip() for body in found if body is not None]


def _gate_header(path):
    """The text of one of the gate's own header files."""
    with open(path, "rb") as handle:
        return handle.read().decode("utf-8", "replace")


def include_guard(path):
    """The include guard of one of the gate's own headers (#320): its first directive is `#ifndef X` (or `#if
    !defined(X)`) and its second `#define X`. A gate header without one is an error, never a header with nothing to
    protect: the scanner could not tell which name a product must not define."""
    try:
        found = header_directives(_gate_header(path))
    except LexError as error:
        raise SystemExit("cscan: gate header %s: %s" % (path, error)) from error
    test = _GUARD_TEST.fullmatch(found[0]) if found else None
    define = _GUARD_DEFINE.fullmatch(found[1]) if len(found) > 1 else None
    name = next((group for group in test.groups() if group), None) if test else None
    if name is None or define is None or define.group(1) != name:
        raise SystemExit("cscan: gate header %s has no include guard (its first directives must be `#ifndef X`, "
                         "`#define X`)" % path)
    return name


def gate_guards(paths):
    """{guard: the normalised paths of the gate headers it guards} of the header files `paths` (`--gate-header`)."""
    found = {}
    for path in paths:
        found.setdefault(include_guard(path), set()).add(os.path.normpath(path))
    return found


# Directives whose operands the preprocessor never macro-expands: a product macro cannot change them.
_UNEXPANDED_DIRECTIVES = frozenset(("include", "include_next", "import", "error", "warning"))
_MACRO_HEAD = re.compile(r"define[ \t]+(%s)(\([^)]*\))?(.*)" % _IDENT_TEXT, re.S)


def directive_names(directive):
    """The identifiers of one directive (without its `#`) that a product macro could change: none of an `#include` or an
    `#error`; of a `#define`, its name and its body without the parameters of a function-like macro."""
    word = re.match(_IDENT_TEXT, directive)
    if word is None or word.group() in _UNEXPANDED_DIRECTIVES:
        return set()
    macro = _MACRO_HEAD.fullmatch(directive)
    if macro is None:
        return {tok for kind, tok in tokens(directive[word.end():]) if kind == "ident"}
    parameters = {tok for kind, tok in tokens(macro.group(2) or "") if kind == "ident"}
    return {macro.group(1)} | {tok for kind, tok in tokens(macro.group(3)) if kind == "ident"} - parameters


def header_names(text):
    """Every identifier of a gate header's source text that a product macro defined before the include would replace
    (#325): its declarations (functions, types, enumerators, objects, parameters), its macros and the names their
    bodies use, and the toolchain names it relies on (`size_t`, `int32_t`, `UINT16_MAX`). Read from the file, never from
    the preprocessed unit, where such a macro has already replaced them."""
    found = set()
    for _, line in logical_lines(text):
        directive = directive_text(line)
        if directive is not None:
            found |= directive_names(directive)
        else:
            found |= {tok for kind, tok in tokens(line) if kind == "ident"}
    return found - KEYWORDS


def header_late_names(text):
    """The names of a gate header's source text that a product macro defined after the include still changes: what the
    text declares (`FileScopeNames`: no parameter names, members or function-body code), its macros and the names their
    bodies use. The rest of `header_names` is read only while the header is included."""
    scope = FileScopeNames()
    found = set()
    for _, line in logical_lines(text):
        directive = directive_text(line)
        if directive is None:
            for kind, tok in tokens(line):
                scope.feed(kind, tok)
        elif _MACRO_HEAD.fullmatch(directive):
            found |= directive_names(directive)
    return (found | scope.names) - KEYWORDS


def per_guard(paths, reader):
    """{guard: the names `reader` reads from the text of the gate headers it guards} of the header files `paths`."""
    found = {}
    for path in paths:
        guard = include_guard(path)
        found.setdefault(guard, set()).update(reader(_gate_header(path)))
    return found


def gate_names(paths):
    """{guard: every name `header_names` reads from the gate headers it guards} of the header files `paths`."""
    return per_guard(paths, header_names)


def gate_late_names(paths):
    """{guard: the names `header_late_names` reads from the gate headers it guards} of the header files `paths`."""
    return per_guard(paths, header_late_names)


_PREFIX_LINE = re.compile(r"[A-Za-z][A-Za-z0-9_]*_")


def read_prefixes(path):
    """The reserved prefixes of the gate-owned third-party libraries (#332): `third_party/RESERVED_PREFIXES`, one per line,
    the file `rules/facts.bzl` hands the scanner (no copy is kept here), and the upper-case spelling of each, which their
    headers use for macros (`MBEDTLS_`, `PSA_`). A line of another shape is an error."""
    with open(path, "rb") as handle:
        lines = handle.read().decode("utf-8", "replace").splitlines()
    bad = [line for line in lines if not _PREFIX_LINE.fullmatch(line)]
    if bad:
        raise SystemExit("cscan: %s: not a reserved prefix: %r" % (path, bad[0]))
    return tuple(sorted(set(lines) | {line.upper() for line in lines}))


class EnteredHeaders:
    """What the source text of each toolchain or vendored header uses (#332, `header_names`), read from the file the line
    marker names. `rules/facts.bzl` makes the toolchain's include trees and the header trees of the target's deps inputs
    of the action, so it is the file the compile read, before any product macro renamed it. Each file is read once, and
    only when a product macro is defined as it is entered. A file that cannot be read is an error, never a header that
    uses no name."""

    def __init__(self):
        self.read = {}

    def names(self, path):
        if path not in self.read:
            try:
                with open(path, "rb") as handle:
                    self.read[path] = header_names(handle.read().decode("utf-8", "replace"))
            except (OSError, LexError) as error:
                raise SystemExit("cscan: header %s, entered while a product macro is defined, cannot be read (#332): %s"
                                 % (path, error)) from error
        return self.read[path]


def watched(name):
    return name in WATCHED_IDENTIFIERS or name.startswith(WATCHED_PREFIXES)


def reserved(name):
    """A name the product may not (re)define: reserved for the implementation, or a keyword."""
    return name.startswith("__") or (name[:1] == "_" and name[1:2].isupper()) or name in KEYWORDS


# Product macro shapes (T046, `macro-shape`): the facts are named `#macro-shape X` and `#undef-product X`.
SHAPE_FACT = "#macro-shape "
UNDEF_PRODUCT_FACT = "#undef-product "
_NOT_IN_A_MACRO = frozenset(("#", "##", "{", "}", ";"))
_OPERAND_START = frozenset("(-!~")
_STATEMENT_WORDS = frozenset("if else for while do switch case default goto return break continue defined".split())


def balanced(toks):
    """True when the parentheses and brackets of the tokens nest properly."""
    stack = []
    for _kind, tok in toks:
        if tok in ("(", "["):
            stack.append(tok)
        elif tok in (")", "]"):
            if not stack or stack.pop() != {")": "(", "]": "["}[tok]:
                return False
    return not stack


def macro_shape_ok(rest):
    """`rest` is the text of a product `#define` after the macro's name. Object-like: a constant or an include guard
    (no `#`, `##`, `defined`, braces, semicolons or statement keywords). Function-like: exactly one parenthesised
    expression with the same restrictions."""
    function_like = rest.startswith("(")
    if function_like:
        if ")" not in rest:
            return False
        rest = rest.split(")", 1)[1]
    toks = list(tokens(rest))
    for kind, tok in toks:
        if tok in _NOT_IN_A_MACRO or (kind == "ident" and tok in _STATEMENT_WORDS):
            return False
    if not balanced(toks):
        return False
    if function_like:
        depth = 0
        for index, (_kind, tok) in enumerate(toks):
            depth += (tok == "(") - (tok == ")")
            if depth == 0:
                return index == len(toks) - 1 and toks[0][1] == "("
        return False
    return object_like_ok(toks)


def object_like_ok(toks):
    """An object-like body is empty (a guard) or one expression: it starts like an operand (not with a binary operator or
    a comma), ends like one, and is not only punctuators (`#define LT <`, `COMMA ,`, `PLUS_ONE + 1` are not constants)."""
    if not toks:
        return True
    first, last = toks[0], toks[-1]
    if all(kind == "punct" for kind, _tok in toks):
        return False
    if first[0] == "punct" and first[1] not in _OPERAND_START:
        return False
    return last[0] != "punct" or last[1] in (")", "]")


def tokens(line):
    """(kind, text) for every token of one preprocessed line, whitespace excluded; digraphs are
    returned in their primary spelling."""
    for match in _TOKEN.finditer(line):
        kind = match.lastgroup
        if kind != "space":
            text = match.group()
            yield kind, _DIGRAPHS.get(text, text) if kind == "punct" else text


class AttributeTracker:
    """Collects every identifier inside `__attribute__((...))` and `[[...]]`, across lines."""

    def __init__(self):
        self.mode = None      # None, "gnu" (after the keyword), "inside-gnu", "inside-bracket"
        self.depth = 0
        self.previous = None  # previous token text, for `[` `[` adjacency

    def feed(self, kind, text):
        """Returns True when this identifier token is inside an attribute list."""
        inside = False
        if self.mode is None:
            if kind == "ident" and text in ATTRIBUTE_INTRODUCERS:
                self.mode, self.depth = "gnu", 0
            elif text == "[" and self.previous == "[":
                self.mode, self.depth = "inside-bracket", 2
        elif self.mode == "gnu":
            if text == "(":
                self.depth += 1
                if self.depth == 2:
                    self.mode = "inside-gnu"
            else:
                self.mode = None      # not followed by `((`: nothing to collect
        else:
            inside = kind == "ident"
            opening, closing = ("(", ")") if self.mode == "inside-gnu" else ("[", "]")
            self.depth += (text == opening) - (text == closing)
            if self.depth <= 0:
                self.mode = None
        self.previous = text
        return inside


def _close(items, end):
    """Index of the `(` that matches the `)` at items[end]."""
    level = 0
    for index in range(end, -1, -1):
        level += (items[index] == ")") - (items[index] == "(")
        if level == 0:
            return index
    return None


_LABELS = ("__attribute__", "__attribute", "__asm__", "__asm", "asm")
_AGGREGATES = ("struct", "union", "enum")


def _top_equals(items):
    """Index of the first `=` outside every parenthesis (an initialiser), or None."""
    level = 0
    for index, text in enumerate(items):
        level += (text == "(") - (text == ")")
        if level == 0 and text == "=":
            return index
    return None


def owners(head):
    """What a `{` at file scope opens, from the declaration head before it: ("function", [name]),
    ("init", [names]) for an initialiser, ("aggregate", []) for a struct/union/enum body, or None
    when the shape is not one the toolchain headers use (the caller then stops trusting the text)."""
    equals = _top_equals(head)
    if equals is not None:
        return "init", declared_names(head[:equals])
    items = list(head)
    while items and items[-1] == ")":
        start = _close(items, len(items) - 1)
        if start is None:
            return None
        before = items[start - 1] if start > 0 else None
        if before in _LABELS:          # trailing __attribute__((...)) or asm("label")
            items = items[:start - 1]
            continue
        if before == "(" and start > 1 and items[start - 2] in _LABELS:
            items = items[:start - 2]
            continue
        if before is not None and _IDENT.fullmatch(before) and before not in KEYWORDS:
            return "function", [before]
        if before == ")":              # int (f)(void) / int (*f(void))(int)
            inner = items[_close(items, start - 1) or 0:start]
            names = [t for t in inner if _IDENT.fullmatch(t) and t not in KEYWORDS and t not in _LABELS]
            return ("function", names) if names else None
        return None
    if any(word in _AGGREGATES for word in head):
        return "aggregate", []
    return None


def declared_names(items):
    """Names a file-scope declarator list declares (fail-closed: every non-keyword identifier)."""
    return [t for t in items if _IDENT.fullmatch(t) and t not in KEYWORDS and t not in _LABELS]


_IDENT = re.compile(r"[A-Za-z_][A-Za-z_0-9]*")


class ToolchainCode:
    """Function bodies and initialisers in toolchain-header text, by name. A product that names one of
    them is charged with every watched identifier the code reaches (`reach`). The text is trusted
    only while it has the shapes the toolchain headers really use; on anything else (a `}` that
    closes nothing, a definition whose name cannot be read, a body left open when the product's text
    resumes) every watched identifier of toolchain text from there on is reported where it is."""

    def __init__(self):
        self.depth = 0
        self.head = []           # token texts of the file-scope declaration being read
        self.opened = None       # (kind, names) of the open body
        self.body = set()
        self.pending = []        # watched (name, file, line) seen in the open body and head
        self.bodies = {}         # name -> identifiers its body or initialiser names
        self.lost = False
        self.direct = set()      # (name, file, line) reported where they are

    def feed(self, kind, text, where):
        if kind == "ident" and watched(text):
            if self.lost:
                self.direct.add((text,) + where)
                return
            self.pending.append((text,) + where)
        if self.lost:
            return
        if self.depth == 0:
            self.file_scope(kind, text)
        else:
            self.in_body(kind, text)

    def file_scope(self, kind, text):
        if text == "{":
            self.opened = owners(self.head)
            if self.opened is None:
                self.lose()
                return
            self.depth, self.body = 1, set()
        elif text == "}":
            self.lose()
        elif text == ";":
            equals = _top_equals(self.head)
            if equals is not None:
                values = {t for t in self.head[equals:] if _IDENT.fullmatch(t)}
                for name in declared_names(self.head[:equals]):
                    self.bodies.setdefault(name, set()).update(values)
            if [t for t in self.head if t != "__extension__"][:1] in (["asm"], ["__asm"], ["__asm__"]):
                self.direct.update(self.pending)    # file-scope asm: code nobody has to call
            self.head, self.pending = [], []
        else:
            self.head.append(text)

    def in_body(self, kind, text):
        if kind == "ident":
            self.body.add(text)
        self.depth += (text == "{") - (text == "}")
        if self.depth:
            return
        kind_of, names = self.opened
        for name in names:
            self.bodies.setdefault(name, set()).update(self.body)
        if kind_of == "function":
            self.head, self.pending = [], []
        else:                    # the declaration goes on after a struct body or `= {...}`
            self.head.append("{}")

    def leave(self):
        """The product's text resumes: a body that is still open spans both."""
        if self.depth and not self.lost:
            self.lose()

    def lose(self):
        self.lost = True
        self.direct.update(self.pending)

    def reach(self):
        """name -> every watched identifier its code reaches, through other toolchain code."""
        found = {name: {i for i in body if watched(i)} for name, body in self.bodies.items()}
        calls = {name: {i for i in body if i in self.bodies and i != name}
                 for name, body in self.bodies.items()}
        changed = True
        while changed:
            changed = False
            for name, callees in calls.items():
                for callee in callees:
                    if not found[callee] <= found[name]:
                        found[name] |= found[callee]
                        changed = True
        return found


# Words before a `(` that opens no parameter list: what the parentheses hold is not a declarator's parameters.
_NOT_DECLARATORS = frozenset(("sizeof", "_Alignof", "_Alignas", "_Static_assert", "_Generic", "__alignof__",
                              "__attribute__", "__attribute", "__asm__", "__asm", "asm", "typeof", "__typeof",
                              "__typeof__", "__declspec"))


class FileScopeNames:
    """The names toolchain text declares (#325), as the preprocessed unit shows them: every identifier outside braces
    (fail-closed: the name of a typedef, a function or an object, and whatever else its declaration names) and every
    enumerator (the first identifier of each item of an `enum` body, at any depth). Member names, the code of function
    bodies and the parameter names of a function declarator are not declarations of the header: a later macro of such a
    name changes nothing the header declared."""

    def __init__(self):
        self.names = set()
        self.enums = []          # per open brace: whether it opened an enum body
        self.head = []           # token texts since the last `;`, `{` or `}`
        self.parens = 0          # parenthesis depth inside the innermost enum body
        self.item = False        # the next identifier starts an enumerator
        self.groups = []         # per open parenthesis outside braces: `ParameterItem` of a parameter list, or None
        self.last = None         # the previous token text

    def feed(self, kind, text):
        if text in ("{", "}", ";"):
            if text == "{":
                self.enums.append("enum" in self.head)
            elif text == "}" and self.enums:
                self.enums.pop()
            self.head, self.parens, self.groups, self.last = [], 0, [], text
            self.item = bool(self.enums) and self.enums[-1] and text == "{"
            return
        self.head.append(text)
        if not self.enums:
            self.declarator(kind, text)
        elif kind == "ident" and text not in KEYWORDS and self.item:
            self.names.add(text)
        self.item = False
        if self.enums and self.enums[-1]:
            self.parens += (text == "(") - (text == ")")
            self.item = text == "," and self.parens == 0
        self.last = text

    def declarator(self, kind, text):
        item = self.groups[-1] if self.groups else None
        if text == "(":
            opens = self.last == ")" or (self.last is not None and _IDENT.fullmatch(self.last) is not None
                                         and self.last not in KEYWORDS and self.last not in _NOT_DECLARATORS)
            self.groups.append(ParameterItem() if opens else None)
        elif item is not None and text in (",", ")"):
            self.names.update(item.names())
            item.words = []
        elif item is not None and text in ("[", "]"):
            item.brackets += (text == "[") - (text == "]")
        elif kind == "ident" and item is not None and not item.brackets:
            item.words.append(text)
        elif kind == "ident" and text not in KEYWORDS:
            self.names.add(text)
        if text == ")" and self.groups:
            self.groups.pop()


class ParameterItem:
    """One item of a parameter list: its words outside brackets. The last of two or more is the parameter's name."""

    def __init__(self):
        self.words = []
        self.brackets = 0

    def names(self):
        return {word for word in self.words[:-1 if len(self.words) > 1 else None] if word not in KEYWORDS}


class GuardTracker:
    """The uses of `rigor_require` in product text, from the token stream of the preprocessed text. A use is a
    call (the name before `(`, after the end of a statement, block, condition or label: a call site with the
    function it is in) or anything else (a declaration, a definition, an address, a member: `misuse`)."""

    def __init__(self):
        self.depth = 0
        self.head = []           # token texts of the file-scope declaration being read
        self.opened = None       # what the open body is: "function" or other
        self.function = None     # name of the function whose body is open
        self.previous = None
        self.pending = None      # (file, line, previous, function) of a name waiting for its next token
        self.calls = set()       # (file, line, function)
        self.misuse = set()      # (file, line)

    def feed(self, kind, text, where):
        if self.pending is not None:
            file, line, before, function = self.pending
            self.pending = None
            if text == "(" and before in CALL_PREVIOUS:
                self.calls.add((file, line, function))
            else:
                self.misuse.add((file, line))
        if kind == "ident" and text == GUARD_NAME:
            self.pending = where + (self.previous, self.function or "<file scope>")
        self.track(text)
        self.previous = text

    def track(self, text):
        if self.depth == 0:
            if text == "{":
                owner = owners(self.head)
                self.opened = owner[0] if owner else None
                self.function = owner[1][0] if owner and owner[0] == "function" and owner[1] else "<unknown>"
                self.depth = 1
            elif text == ";":
                self.head = []
            elif text != "}":
                self.head.append(text)
            return
        self.depth += (text == "{") - (text == "}")
        if self.depth == 0:
            self.function = None
            self.head = [] if self.opened == "function" else self.head + ["{}"]

    def finish(self):
        if self.pending is not None:
            self.misuse.add(self.pending[:2])
            self.pending = None


_DECLARATOR_END = frozenset((",", ";", "[", "=", ":", ")"))   # what may follow the name a declaration declares
_SIZEOF_LIKE = ("sizeof", "_Alignof", "__alignof__", "_Alignas", "typeof", "__typeof__", "__typeof", "_Atomic")


class StoreTracker:
    """The names that appear in declarations which store something (check 59): a struct or union member
    (`member`), a file-scope object (`object`), a typedef (`typedef`). Function declarators (a `(` that does not
    belong to an attribute, `sizeof` and the like, or an array bound), parameters, locals of a function and
    initialisers are not storage declarations. Every identifier of such a declaration before its `=` that is not followed by `,`, `;`, `[`, `:`
    or `=` (so not a declared name) is a fact, written `<where> <name>`; the `symbols` gate keeps those that name an
    object type of a vendored library."""

    def __init__(self):
        self.frames = []        # (head, kind) of the declarations the open braces interrupt
        self.kind = "file"      # of the innermost open brace: file | agg (struct, union, enum body) | other
        self.head = []          # (name, file, line) of the identifiers of the declaration being read
        self.first = None       # its first token
        self.parens = 0
        self.brackets = 0
        self.function = False   # a declarator `(` was seen before any `=`
        self.equals = False
        self.aggregate = False  # struct, union or enum was seen
        self.previous = None
        self.pending = None     # the last identifier, until the next token says whether it names the declarator
        self.found = set()

    def reset(self):
        self.head, self.first, self.parens, self.brackets, self.pending = [], None, 0, 0, None
        self.function = self.equals = self.aggregate = False

    def feed(self, kind, text, where):
        if self.pending is not None and text not in _DECLARATOR_END:
            self.head.append(self.pending)      # followed by `*`, a word, `{`...: a type or tag name, not the declarator
        self.pending = None
        if self.first is None:
            self.first = text
        if text == "{" and self.parens == 0:
            self.open(text)
        elif text == "}" and self.parens == 0:
            self.close()
        elif text == ";" and self.parens == 0:
            self.end()
        else:
            self.word(kind, text, where)
        self.previous = text

    def word(self, kind, text, where):
        if text == "(":
            if self.parens == 0 and self.brackets == 0 and not self.equals and self.previous not in _LABELS \
                    and self.previous not in _SIZEOF_LIKE:
                self.function = True
            self.parens += 1
        elif text == ")":
            self.parens = max(0, self.parens - 1)
        elif text == "[":
            self.brackets += 1
        elif text == "]":
            self.brackets = max(0, self.brackets - 1)
        elif text == "=" and self.parens == 0 and self.brackets == 0:
            self.equals = True
        elif kind == "ident" and not self.equals and self.parens == 0 and text not in KEYWORDS \
                and text not in _LABELS:
            self.pending = (text,) + where
        if text in _AGGREGATES:
            self.aggregate = True

    def open(self, text):
        aggregate = self.aggregate and not self.function and not self.equals
        self.frames.append((self.head, self.first, self.function, self.equals, self.aggregate, self.kind))
        # a body that belongs to the declaration being read (an initialiser, a function) keeps its declaration out
        self.kind = "agg" if aggregate else "other"
        self.reset()

    def close(self):
        if not self.frames:
            self.kind = "file"
            self.reset()
            return
        head, first, function, equals, aggregate, kind = self.frames.pop()
        closing = self.kind
        self.kind = kind
        self.reset()
        if closing == "agg" or equals:      # the declaration goes on: `} name;` or `= {...};`
            self.head, self.first, self.function, self.equals, self.aggregate = head, first, function, equals, aggregate

    def end(self):
        if self.kind in ("file", "agg") and not self.function and self.head:
            where = "typedef" if self.first == "typedef" else ("member" if self.kind == "agg" else "object")
            for name, file, line in self.head:
                self.found.add(("%s %s" % (where, name), file, line))
        self.reset()

_PUNCT_PAIRS = frozenset("-> == != <= >= && || ++ -- << >> += -= *= /= %= &= |= ^= <<= >>=".split())
_TYPE_WORDS = frozenset("""
    char short int long signed unsigned float double void _Bool struct union enum const volatile static extern
    register auto typedef inline _Atomic
""".split())
_STATEMENT_HEADS = ("if", "while", "for", "switch")
_BEFORE_VALUE = frozenset((None, "(", ",", "?", ":", "=", "return", "+", "-", "*", "/", "|", "^", "!", "~", "<", ">",
                           "==", "!=", "<=", ">=", "&&", "||", "<<", ">>", "{"))
_AFTER_VALUE = frozenset((None, ")", "+", "-", "?", ":", ","))


def merge_puncts(items):
    """The (text, where) tokens with the multi-character operators joined: the scanner reads punctuation one character at a time."""
    merged, index = [], 0
    while index < len(items):
        text, where = items[index]
        for width in (3, 2):
            joined = "".join(t for t, _w in items[index:index + width])
            if len(joined) == width and not any(_IDENT.fullmatch(t) for t, _w in items[index:index + width]) \
                    and joined in _PUNCT_PAIRS:
                text, index = joined, index + width - 1
                break
        merged.append((text, where))
        index += 1
    return merged


def call_group(texts, start):
    """Index of the `)` that closes the `(` at texts[start], or None."""
    level = 0
    for index in range(start, len(texts)):
        level += (texts[index] == "(") - (texts[index] == ")")
        if level == 0:
            return index
    return None


class EscapeTracker:
    """Addresses of automatic objects that leave their function (check 64), per function body, from the token stream:
    `return`, `store` (an assignment whose left side is not storage of the function itself: a global, a static, a
    pointer parameter's or local's target) and `call NAME` (an argument of a call; the `symbols` gate keeps the
    registration functions of vendored libraries). An address is `&local` (not `&p->m` or `&p[i]` of a pointer), a
    local array's name used as a value, or a local pointer assigned one (in statement order). Declared in the
    function: locals, parameters, `static`/`extern` ones are not automatic. Facts are `<site> ` with file and line."""

    def __init__(self):
        self.depth = 0
        self.head = []
        self.function = False
        self.body = []
        self.params = []
        self.found = set()

    def feed(self, kind, text, where):
        if self.depth == 0:
            if text == "{":
                owner = owners(self.head)
                self.function = bool(owner and owner[0] == "function")
                self.params = self.head[:] if self.function else []
                self.body = []
                self.depth = 1
            elif text == ";" or text == "}":
                self.head = []
            else:
                self.head.append(text)
            return
        self.depth += (text == "{") - (text == "}")
        if self.depth == 0:
            if self.function:
                self.analyse()
            self.function, self.head, self.body = False, [], []
        elif self.function:
            self.body.append((text, where))

    def analyse(self):
        scope = FunctionScope(self.params)
        for statement in split_statements(merge_puncts(self.body)):
            self.found.update(scope.statement(statement))


def split_statements(items):
    """The statements of a function body: `;`, braces, a controlling `if (...)`/`while (...)`/`for (...)`/`switch (...)`
    header, `else`, `do` and labels end one; semicolons inside parentheses (`for (;;)`) do not."""
    statement, depth = [], 0
    for text, where in items:
        if text in ("{", "}") and depth == 0:
            if statement:
                yield statement
            statement = []
            continue
        statement.append((text, where))
        depth += (text in ("(", "[")) - (text in (")", "]"))
        head = statement[0][0] in _STATEMENT_HEADS
        if depth == 0 and (text == ";" or (head and text == ")" and text_balanced(statement))):
            yield statement
            statement = []
        elif depth == 0 and text in ("else", "do") and len(statement) == 1:
            statement = []
    if statement:
        yield statement


def text_balanced(statement):
    texts = [t for t, _w in statement]
    return texts.count("(") == texts.count(")") and "(" in texts


class FunctionScope:
    """What is known about the names of one function while its statements are read in order."""

    def __init__(self, head):
        self.kinds = {}         # name -> plain | array | pointer | static (a static or extern: not automatic)
        self.derived = set()    # local pointers that hold the address of an automatic object
        self.read_parameters(head)

    def read_parameters(self, head):
        if not head or head[-1] != ")":
            return
        start = _close(head, len(head) - 1)
        if start is None:
            return
        for declarator in split_top(head[start + 1:-1], ","):
            if declarator != ["void"]:
                self.declare(declarator, parameter=True)

    def declare(self, texts, parameter=False):
        cut = _top_equals(texts)
        words = texts if cut is None else texts[:cut]
        names = [i for i, t in enumerate(words) if _IDENT.fullmatch(t) and t not in KEYWORDS and t not in _LABELS]
        if "(" in words:
            names = [i for i in names if words[i - 1] in ("(", "*")][:1]
        if not names:
            return
        position = names[-1]
        name = words[position]
        after = words[position + 1:]
        if "static" in words or "extern" in words:
            kind = "static"
        elif "(" in words or "*" in words[:position] or (parameter and "[" in after):
            kind = "pointer"
        elif "[" in after:
            kind = "array"
        else:
            kind = "plain"
        self.kinds[name] = kind
        self.derived.discard(name)

    def is_declaration(self, texts):
        cut = _top_equals(texts)
        words = texts if cut is None else texts[:cut]
        if not words or words[0] in ("return", "goto", "case", "default", "break", "continue", "*", "(") \
                or words[0] in _STATEMENT_HEADS:
            return False
        if words[0] in _TYPE_WORDS:
            return True
        for left, right in zip(words, words[1:]):
            if _IDENT.fullmatch(left) and left not in KEYWORDS and (_IDENT.fullmatch(right) and right not in KEYWORDS):
                return True
        return any(a not in KEYWORDS and _IDENT.fullmatch(a) and b == "*" and c not in ("*",) and _IDENT.fullmatch(c)
                   for a, b, c in zip(words, words[1:], words[2:])) and "->" not in words and "." not in words

    def statement(self, items):
        if items[-1][0] == ";":
            items = items[:-1]
        if not items:
            return set()
        texts = [t for t, _w in items]
        where = items[0][1]
        found = set()
        if texts and texts[0] == "return":
            if self.tainted(texts[1:]):
                found.add(("return",) + where)
        elif self.is_declaration(texts):
            found.update(self.declaration(items, texts))
        else:
            found.update(self.assignment(items, texts))
        found.update(self.calls(items, texts))
        return found

    def declaration(self, items, texts):
        for chunk in split_top(texts, ","):
            self.declare(chunk)
            cut = _top_equals(chunk)
            names = [t for t in chunk[:cut] if t in self.kinds] if cut is not None else []
            if cut is not None and names and self.kinds[names[-1]] == "pointer" and self.tainted(chunk[cut + 1:]):
                self.derived.add(names[-1])
        return ()

    def assignment(self, items, texts):
        cut = _top_equals(texts)
        if cut is None or cut == 0:
            return ()
        left, right = texts[:cut], texts[cut + 1:]
        if not self.tainted(right):
            if len(left) == 1:
                self.derived.discard(left[0])
            return ()
        if len(left) == 1 and self.kinds.get(left[0]) == "pointer":
            self.derived.add(left[0])
            return ()
        return [("store",) + items[0][1]] if self.through_pointer(left) else ()

    def through_pointer(self, left):
        """Is the left side storage outside the function's own frame?"""
        if left[0] in ("*", "("):
            return True
        kind = self.kinds.get(left[0])
        if kind in (None, "static"):
            return True
        if kind == "pointer":
            return len(left) > 1
        return "->" in left

    def calls(self, items, texts):
        found = set()
        for index, text in enumerate(texts[:-1]):
            if not (_IDENT.fullmatch(text) and text not in KEYWORDS and text not in _LABELS and texts[index + 1] == "("):
                continue
            end = call_group(texts, index + 1)
            if end is None:
                continue
            for argument in split_top(texts[index + 2:end], ","):
                if self.tainted(argument):
                    found.add(("call " + text,) + items[index][1])
        return found

    def tainted(self, texts):
        """Does the expression, outside calls, subscripts and `sizeof`, produce the address of an automatic object?"""
        stack, previous, closed = [], None, None
        index = 0
        while index < len(texts):
            text = texts[index]
            nested = bool(stack) and "call" in stack
            if text == "sizeof":
                index = (call_group(texts, index + 1) or index) + 1 if index + 1 < len(texts) and texts[index + 1] == "(" \
                    else index + 2
                previous = "x"
                continue
            if text in ("(", "["):
                stack.append("call" if text == "[" or (previous is not None and (_IDENT.fullmatch(previous) or previous in (")", "]"))
                                                      and previous not in KEYWORDS) else "group")
            elif text in (")", "]"):
                closed = stack.pop() if stack else None
            elif not nested and self.address_here(texts, index, previous, closed):
                return True
            if text not in (")", "]"):
                closed = None
            previous = text
            index += 1
        return False

    def address_here(self, texts, index, previous, closed):
        text = texts[index]
        after = texts[index + 1] if index + 1 < len(texts) else None
        if text == "&" and previous in _BEFORE_VALUE or (text == "&" and closed == "group"):
            name = after
            kind = self.kinds.get(name)
            further = texts[index + 2] if index + 2 < len(texts) else None
            if kind in ("plain", "array"):
                return True
            return kind == "pointer" and further not in ("->", "[", ".")
        kind = self.kinds.get(text)
        if kind == "array" or (kind == "pointer" and text in self.derived):
            return (previous in _BEFORE_VALUE and previous not in ("*", "!", "~", "<", ">", "==", "!=", "<=", ">=",
                                                                    "&&", "||", "=", "/", "{") or closed == "group") \
                and after in _AFTER_VALUE
        return False


def split_top(texts, separator):
    """`texts` cut at the separator outside every bracket."""
    chunks, current, level = [], [], 0
    for text in texts:
        level += (text in ("(", "[", "{")) - (text in (")", "]", "}"))
        if text == separator and level == 0:
            chunks.append(current)
            current = []
        else:
            current.append(text)
    chunks.append(current)
    return chunks


class Collector:
    def __init__(self, system_roots, vendor_markers=(), gate_markers=(), output_root=None, gate_guards=None,
                 gate_names=None, gate_late=None, prefixes=(), headers=None, inert=None, *, product_cell, product_root):
        self.roots = [os.path.normpath(root) + "/" for root in system_roots]
        # The cell of the target being scanned (#361): a file of another cell of the output root is the gate's.
        self.product_cell = product_cell
        # The action's real output root (#317): the only place a gate-owned file can be (`OutputRoot`).
        self.output_root = _root(output_root)
        # The cell's directory as Buck2 renders it for the action (`--product-root`, #402), below the same working
        # directory: how a fact names a source of the cell.
        self.product_root = ProductRoot(product_root, product_cell, self.output_root.base)
        self.shown_files = {}
        # Gate-owned third-party header trees (`/art/<gate cell>/third_party/`, T108): text there is not the
        # product's either. A marker counts only right after `buck-out/<version>` (T133, `vendor_tail`).
        self.vendor = [marker for marker in vendor_markers if marker]
        # Path fragments of the gate's own header trees, for a gate that is the root cell (T131): `/<cell>/<pkg>/__<name>__/`.
        self.gate_markers = [marker for marker in gate_markers if marker]
        # The include guards of the gate's own headers (#320, `gate_guards`): name -> the files that may define it.
        self.gate_guards = dict(gate_guards or {})
        # What the text of each gate header uses (#325, `gate_names`): guard -> names a product must not define.
        self.gate_names = dict(gate_names or {})
        # Of those, what a macro defined after the include still changes (`gate_late_names`); None: all of them.
        self.gate_late = self.gate_names if gate_late is None else dict(gate_late)
        # The reserved prefixes of the vendored libraries (#332, `read_prefixes`) and the reader of the source text of
        # the toolchain and vendored headers the unit enters (`EnteredHeaders`); None: no such reading.
        self.prefixes = tuple(prefixes)
        self.headers = headers
        # What the toolchain and vendored text of each file spells in the unit's second preprocessor run, where no product
        # macro expands (#340, `facts_inert.py`), and in this one (`spelled`); None: no second run.
        self.inert = inert
        self.spelled = {}
        self.entered = []      # (len(macros) then, path) of every toolchain or vendored header the compiler entered
        self.file_scope = FileScopeNames()
        self.pragmas = set()
        self.attributes = set()
        self.identifiers = set()
        self.gate_identifiers = set()   # the same facts from the gate's own files (T131)
        self.guards = GuardTracker()
        self.stores = StoreTracker()
        self.escapes = EscapeTracker()
        self.line_directives = set()
        self.system_includes = set()   # (header name, file, line): a toolchain header a product file includes
        self.stack = []        # files we will return to (flag 1 pushes, flag 2 pops)
        self.current = None    # the file the compiler is really in; None before the first marker
        self.number = 0
        self.toolchain = ToolchainCode()
        self.uses = {}         # identifier -> {(file, line)} of every use in product text
        self.macros = []       # (directive, name, file, line, gate, rest, path) of every product #define/#undef
        self.toolchain_macros = set()
        self.depth = 0         # brace depth of the product's own text
        self.previous = None   # the previous token of the product's own text, for `[` `static`
        self.declared = set()  # names a toolchain header declares as functions (file-scope `name (`)
        self.libc_sites = {}        # name -> {(file, line)}: a product call `name (` (T-55, `libc_calls`)
        self.sys_prev = None   # the previous token of toolchain text

    def is_system(self, path):
        if path.startswith("<"):   # "<built-in>" and "<command line>": the compiler's own text
            return True
        norm = os.path.normpath(path) + "/"
        return any(norm.startswith(root) for root in self.roots) \
            or vendor_tail(path, self.vendor, self.output_root) is not None

    def is_gate(self, path):
        """The compiler read `path` from the gate's own output tree: another cell than the product's, or a header tree
        the rule named (`--gate-marker`)."""
        return is_gate_path(path, self.product_cell, self.gate_markers, self.output_root)

    def shown(self, path):
        """How a fact names the file the compiler read (#402): the compiler's own text (`<built-in>`), a toolchain or
        vendored header and a file of the action's output root as `display_file` writes them; any other file only as a
        source of the scanned cell, by its product-relative path (`ProductRoot.relative`), else the scan stops
        (`PathRefused`)."""
        found = self.shown_files.get(path)
        if found is None:
            if path.startswith("<") or self.is_system(path) or self.output_root.tree(path) is not None:
                found = display_file(path)
            else:
                found = display_file(self.product_root.relative(path))
            self.shown_files[path] = found
        return found

    def root_name(self, path):
        """`path` relative to the most specific system root that holds it (`sys/types.h`), or None."""
        norm = os.path.normpath(path)
        held = [root for root in self.roots if (norm + "/").startswith(root)]
        return norm[len(max(held, key=len)):] if held else None

    def header_name(self, path):
        norm = os.path.normpath(path)
        for root in self.roots:
            if (norm + "/").startswith(root):
                return norm[len(root):]
        return self.shown(path)

    def marker(self, match):
        """Follow one line marker. The compiler writes flag 1 (enter include) and flag 2 (return)
        itself; a marker with neither is either the compiler resynchronising line numbers (same
        file, moving forward, or the very first marker of the text) or a user `#line`, and
        a user `#line` is never believed: the file name stays what the compiler is really reading."""
        line = int(match.group(1))
        name = match.group(2).replace('\\"', '"').replace("\\\\", "\\")
        flags = match.group(3).split()
        if self.current is None:
            self.current, self.number = name, line - 1
        elif "1" in flags:
            self.entering(name)
            self.stack.append(self.current)
            self.current, self.number = name, line - 1
        elif "2" in flags:
            if self.stack and self.stack[-1] == name:
                self.stack.pop()
                self.current, self.number = name, line - 1
            else:
                self.line_directive(name)
        elif flags:   # only system-header flags: the compiler restating the current file
            self.number = line - 1
        elif name == self.current and line > self.number:
            self.number = line - 1
        else:
            self.line_directive(name)
            self.number = line - 1

    def entering(self, name):
        """A toolchain header entered inside a product brace (a function body, a struct) puts its
        text, and whatever product macros made of it, into the product's code.
        A toolchain header that product text includes at any depth is also recorded (`system_includes`), and every
        toolchain or vendored header with the place it comes in the unit's macros (`entered`, #332)."""
        if not name.startswith("<") and self.is_system(name):
            self.entered.append((len(self.macros), name))
        if not name.startswith("<") and not self.is_system(self.current) and not self.is_gate(self.current):
            relative = self.root_name(name)
            if relative is not None:
                self.system_includes.add((relative, self.shown(self.current), self.number))
        if self.depth > 0 and not name.startswith("<") and self.is_system(name) \
                and not self.is_system(self.current):
            self.identifiers.add(("#include <%s>" % self.header_name(name),
                                  self.shown(self.current), self.number))

    def line_directive(self, name):
        self.line_directives.add((name, self.shown(self.current), self.number + 1))

    def scan(self, text):
        attributes = AttributeTracker()
        was_system = True
        for raw in text.split("\n"):
            self.number += 1
            marker = _MARKER.match(raw)
            if marker:
                self.marker(marker)
                continue
            current = self.current if self.current is not None else "<unknown>"
            system = self.is_system(current)
            if was_system and not system:
                self.toolchain.leave()
            was_system = system
            where = (self.shown(current), self.number)
            gate = not system and self.is_gate(current)
            definition = _DEFINITION.match(raw)
            if definition:
                if system:
                    self.toolchain_macros.add(definition.group(2))
                else:
                    self.macros.append((definition.group(1), definition.group(2)) + where
                                       + (gate, definition.group(3), current))
                continue
            pragma = _PRAGMA.match(raw)
            if system:
                if not pragma:
                    vendor = vendor_tail(current, self.vendor, self.output_root) is not None
                    spelled = self.spelled.setdefault(current, set())
                    for kind, tok in tokens(raw):
                        self.toolchain.feed(kind, tok, where)
                        self.file_scope.feed(kind, tok)
                        self.note_declared(tok, vendor)
                        if kind == "ident":
                            spelled.add(tok)
                continue
            if pragma:
                self.pragmas.add(where + (pragma.group(1).strip(),))
                continue
            self.scan_line(raw, where, attributes, gate)
        self.toolchain.leave()
        self.guards.finish()

    def scan_line(self, raw, where, attributes, gate=False):
        for kind, tok in tokens(raw):
            if attributes.feed(kind, tok):
                self.attributes.add((tok,) + where)
            if kind == "ident":
                self.uses.setdefault(tok, set()).add(where)
                if watched(tok) or tok in EXTENSION_KEYWORDS:
                    (self.gate_identifiers if gate else self.identifiers).add((tok,) + where)
                if tok == "static" and self.previous == "[":
                    (self.gate_identifiers if gate else self.identifiers).add((STATIC_BRACKET,) + where)
            if tok == "(" and not gate and self.previous is not None and _IDENT.fullmatch(self.previous) \
                    and self.previous not in KEYWORDS and self.previous not in _LABELS:
                self.libc_sites.setdefault(self.previous, set()).add(where)
            self.previous = tok
            if not gate:
                self.guards.feed(kind, tok, where)
                self.stores.feed(kind, tok, where)
                self.escapes.feed(kind, tok, where)
            self.depth += (tok == "{") - (tok == "}")

    def note_declared(self, tok, vendor=False):
        """A toolchain identifier followed by `(` at file scope names a function the header declares (or a macro-free
        spelling of one). Bodies are skipped: their calls are not declarations. A header of a gate-owned third-party
        library does not count: its functions are judged by the library's own export list, and an inline one has no symbol."""
        if not vendor and tok == "(" and self.toolchain.depth == 0 and self.sys_prev is not None \
                and _IDENT.fullmatch(self.sys_prev) and self.sys_prev not in KEYWORDS \
                and self.sys_prev not in _LABELS:
            self.declared.add(self.sys_prev)
        self.sys_prev = tok

    def libc_calls(self):
        """Product calls of a function a toolchain header declares, whether or not clang lowers them inline."""
        return sorted((name, file, line) for name in self.declared & set(self.libc_sites)
                      for file, line in self.libc_sites[name])

    def charged(self):
        """Watched identifiers the product reaches through toolchain code, at the places it names it."""
        found = set(self.toolchain.direct)
        for name, reached in self.toolchain.reach().items():
            for file, line in self.uses.get(name, ()):
                found.update((ident, file, line) for ident in reached)
        return found

    def foreign_guard(self, name, path, gate):
        """A `#define`/`#undef` of a gate header's include guard (#320) that is not that header's own: neither text read
        from the gate's header trees (`gate`) nor the very header file the guard was read from (the gate's own sources
        include their headers at their source path)."""
        return name in self.gate_guards and not gate and os.path.normpath(path) not in self.gate_guards[name]

    def headers_read(self):
        """{guard: the place in `macros` of its own `#define`} of the gate headers this unit read."""
        return {name: index for index, (directive, name, _file, _line, gate, _rest, path) in enumerate(self.macros)
                if directive == "define" and name in self.gate_guards and not self.foreign_guard(name, path, gate)}

    def shadowing(self, name, path, gate, read, index):
        """A `#define`/`#undef` of a name the unit's toolchain text declares (#325), or of a name the text of a gate
        header the unit read uses, when it is not that header's own: neither gate text nor one of the files of the
        headers that use the name. Before the header any name of its text counts; after it, what it declares, its macros
        and the names their bodies use (a parameter or the code of an inline function is no longer read)."""
        if name in self.file_scope.names:
            return True
        users = [guard for guard, at in read.items() if name in self.gate_names.get(guard, ())
                 and (index < at or name in self.gate_late.get(guard, ()))]
        own = set().union(*(self.gate_guards[guard] for guard in users))
        return bool(users) and not gate and os.path.normpath(path) not in own

    def renames(self, index, directive, name, gate):
        """A product `#define` still defined when a toolchain or vendored header is entered whose source text uses its name
        (#332), or whose text produces the name only by token pasting (#340, `produces`): it has already renamed what that
        text declares in the unit, so neither `FileScopeNames` nor the stored names see the real name (`#define lv_obj_t
        my_obj_t` before `lvgl.h`, `#define N *NN` before `mbedtls/bignum.h`, `#define memcpy my_copy` before
        `<string.h>`, `#define sinf my_sinf` before `<math.h>`, `#define private_s s` before `mbedtls/bignum.h`). An
        `#undef` of the name ends it."""
        if self.headers is None or gate or directive != "define":
            return False
        end = next((at for at in range(index + 1, len(self.macros)) if self.macros[at][:2] == ("undef", name)),
                   len(self.macros))
        return any(name in self.headers.names(path) or self.produces(path, name)
                   for at, path in self.entered if index < at <= end)

    def produces(self, path, name):
        """The text of `path` spells `name` in the second run, where no product macro expands, and not in this one: a
        product macro renamed it, also where the header builds the name with `##` (`__MATH_PRECNAME(sin, f)` is `sinf`,
        `MBEDTLS_PRIVATE(s)` is `private_s`), which its source text never spells (#340)."""
        return self.inert is not None and name in self.inert.get(path, ()) and name not in self.spelled.get(path, ())

    def macro_facts(self):
        """Product #define/#undef of a reserved name, a keyword, a macro the toolchain defines, a name the toolchain
        declares, a gate header's include guard, a name a gate header it read uses or a name with a vendored library's
        reserved prefix; a `#define` still defined when a toolchain or vendored header whose text uses its name is
        entered; a `#define` whose body is not a constant, a guard or one parenthesised expression; an `#undef` of a
        macro the product defined."""
        found = set()
        defined = set()
        read = self.headers_read()
        for index, (directive, name, file, line, gate, rest, path) in enumerate(self.macros):
            flagged = (name is None or reserved(name) or name in self.toolchain_macros
                       or (name == GUARD_NAME and not gate) or self.foreign_guard(name, path, gate)
                       or self.shadowing(name, path, gate, read, index)
                       or (not gate and name.startswith(self.prefixes)) or self.renames(index, directive, name, gate))
            if flagged:
                found.add(("#%s %s" % (directive, name or "?"), file, line))
            elif not gate and directive == "define" and not macro_shape_ok(rest):
                found.add((SHAPE_FACT + name, file, line))
            elif not gate and directive == "undef" and name in defined:
                found.add((UNDEF_PRODUCT_FACT + name, file, line))
            if directive == "define" and name:
                defined.add(name)
        return found

    def result(self):
        misuse = {(GUARD_NAME, file, line) for file, line in self.guards.misuse}
        product = self.identifiers | self.charged() | self.macro_facts() | misuse
        found = [(a, f, n, False) for a, f, n in product]
        found += [(a, f, n, True) for a, f, n in self.gate_identifiers - product]
        document = {
            "pragmas": [{"file": f, "line": n, "text": t} for f, n, t in sorted(self.pragmas)],
            "attributes": [{"name": a, "file": f, "line": n} for a, f, n in sorted(self.attributes)],
            "identifiers": [{"name": a, "file": f, "line": n, "gate": g} for a, f, n, g in sorted(found)],
            "guards": [{"file": f, "line": n, "function": fn} for f, n, fn in sorted(self.guards.calls)],
            "system_includes": [{"name": a, "file": f, "line": n} for a, f, n in sorted(self.system_includes)],
            "line_directives": [{"name": a, "file": f, "line": n} for a, f, n in sorted(self.line_directives)],
        }
        if self.stores.found:
            document["stored"] = [{"name": a, "file": f, "line": n} for a, f, n in sorted(self.stores.found)]
        if self.escapes.found:
            document["escapes"] = [{"name": a, "file": f, "line": n} for a, f, n in sorted(self.escapes.found)]
        calls = self.libc_calls()
        if calls:
            document["libc_calls"] = [{"name": a, "file": f, "line": n} for a, f, n in calls]
        return document


def read_relro(nm, path):
    """Names of the defined symbols in a `.data.rel.ro*` section (`--format=sysv` names the section).

    This only ever removes names from `mutable`: output that does not parse gives the empty set, which
    reports more and never less."""
    done = subprocess.run([nm, "-g", "--defined-only", "--format=sysv", path], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, universal_newlines=True)
    if done.returncode != 0:
        raise SystemExit("cscan: nm failed on %s: %s" % (path, done.stderr))
    relro = set()
    for line in done.stdout.splitlines():
        cells = [cell.strip() for cell in line.split("|")]
        if len(cells) == 7 and cells[6].startswith(RELRO_PREFIXES):
            relro.add(cells[0])
    return relro


def section_class(section, kind):
    """`ro`, `data`, `bss` or `tls` for a section a data symbol lives in; None for anything else
    (code, `.init_array`, `.eh_frame`, notes: not program data). A `TLS` symbol is always `tls`."""
    for prefix, name in DATA_SECTIONS:
        if section.startswith(prefix):
            return "tls" if kind == "TLS" else name
    return "tls" if kind == "TLS" else None


def read_data(nm, path):
    """Every defined data object of one object file, external and `static`: a list of
    {"name", "size", "section", "local"} sorted by name (`--format=sysv`, whose Size column is hex)."""
    done = subprocess.run([nm, "--defined-only", "--format=sysv", path], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, universal_newlines=True)
    if done.returncode != 0:
        raise SystemExit("cscan: nm failed on %s: %s" % (path, done.stderr))
    found = []
    for line in done.stdout.splitlines():
        cells = [cell.strip() for cell in line.split("|")]
        if len(cells) != 7 or cells[3] not in DATA_TYPES:
            continue
        name, letter, kind, size, section = cells[0], cells[2], cells[3], cells[4], cells[6]
        klass = section_class(section, kind)
        if klass is None:
            continue
        try:
            number = int(size, 16)
        except ValueError:
            raise SystemExit("cscan: unreadable nm size %r in %s" % (size, path))
        found.append({"name": name, "size": number, "section": klass, "local": letter.islower()})
    return sorted(found, key=lambda item: (item["name"], item["section"], item["size"], item["local"]))


def read_symbols(nm, path):
    """(defined, weak_defined, undefined, mutable) external symbol names of one object file.

    `mutable` are the defined ones that live in writable storage (`MUTABLE_TYPES`)."""
    done = subprocess.run([nm, "-g", "--format=posix", path], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, universal_newlines=True)
    if done.returncode != 0:
        raise SystemExit("cscan: nm failed on %s: %s" % (path, done.stderr))
    defined, weak, undefined, mutable = set(), set(), set(), set()
    for line in done.stdout.splitlines():
        parts = line.split()
        if len(parts) < 2:
            raise SystemExit("cscan: unreadable nm line %r in %s" % (line, path))
        name, kind = parts[0], parts[1]
        if kind in UNDEFINED_TYPES:
            undefined.add(name)
        else:
            defined.add(name)
            if kind in WEAK_DEFINED_TYPES:
                weak.add(name)
            if kind in MUTABLE_TYPES:
                mutable.add(name)
    return sorted(defined), sorted(weak), sorted(undefined), sorted(mutable - read_relro(nm, path))


def read_text(path):
    with open(path, "rb") as handle:
        return handle.read().decode("utf-8", "replace")


def inert_names(args, output_root, path):
    """{file: identifiers} that the toolchain and vendored text of the unit's second preprocessor run spells (#340), or
    None for a unit without one."""
    if path is None:
        return None
    collector = Collector(args.system_root, args.vendor_marker, args.gate_marker, output_root,
                          product_cell=args.product_cell, product_root=args.product_root)
    collector.scan(read_text(path))
    return collector.spelled


def build_unit(args, name, preprocessed, obj, output_root, guards=None, names=None, late=None, prefixes=(), headers=None):
    collector = Collector(args.system_root, args.vendor_marker, args.gate_marker, output_root, guards, names, late,
                          prefixes, headers, inert_names(args, output_root, dict(args.inert).get(name)),
                          product_cell=args.product_cell, product_root=args.product_root)
    collector.scan(read_text(preprocessed))
    defined, weak, undefined, mutable = read_symbols(args.nm, obj)
    unit = {"name": name, "defined": defined, "weak": weak, "undefined": undefined, "mutable": mutable,
            "data": read_data(args.nm, obj)}
    unit.update(collector.result())
    return unit


def main(argv):
    parser = argparse.ArgumentParser(prog="cscan", allow_abbrev=False)
    parser.add_argument("--label", required=True)
    parser.add_argument("--kind", required=True)
    parser.add_argument("--dep", action="append", default=[])
    parser.add_argument("--nm", required=True)
    parser.add_argument("--system-root", action="append", default=[])
    parser.add_argument("--vendor-marker", action="append", default=[])
    parser.add_argument("--gate-marker", action="append", default=[])
    parser.add_argument("--gate-header", action="append", default=[],
                        help="a header file of the gate's own libraries, whose include guard (#320) and names (#325) "
                             "are reserved")
    parser.add_argument("--reserved-prefixes", help="third_party/RESERVED_PREFIXES: a product may not #define or #undef "
                             "a name with one of them, or its upper-case spelling (#332)")
    parser.add_argument("--system-lib", action="append", default=[])
    parser.add_argument("--unit", nargs=3, action="append", default=[],
                        metavar=("NAME", "PREPROCESSED", "OBJECT"))
    parser.add_argument("--inert", nargs=2, action="append", default=[], metavar=("NAME", "INERT"),
                        help="the unit's second preprocessor run, where no product macro expands (#340, facts_inert.py)")
    parser.add_argument("--gate-cell", required=True, help="the cell of the gate's own targets (rules/facts.bzl)")
    parser.add_argument("--product-cell", required=True,
                        help="the cell of the scanned target, whose labels are written without a cell (#361)")
    parser.add_argument("--product-root", required=True,
                        help="the directory of that cell, as Buck2 renders its cell root for the action (#402)")
    parser.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    stray = sorted(set(name for name, _ in args.inert) - set(unit[0] for unit in args.unit))
    if stray:
        raise SystemExit("cscan: --inert names no --unit: %s" % ", ".join(stray))
    try:
        output_root = OutputRoot.of_output(args.out)
    except ValueError as exc:
        raise SystemExit("cscan: %s" % exc)
    guards, names, late = gate_guards(args.gate_header), gate_names(args.gate_header), gate_late_names(args.gate_header)
    prefixes = read_prefixes(args.reserved_prefixes) if args.reserved_prefixes else ()
    headers = EnteredHeaders()
    try:
        units = sorted((build_unit(args, *u, output_root, guards, names, late, prefixes, headers) for u in args.unit),
                       key=lambda u: u["name"])
    except ValueError as exc:   # a cell root or a path that is no source of the cell (#402): never passed through
        raise SystemExit("cscan: %s" % exc)
    document = {"schema": SCHEMA, "label": bind_label(args.label, args.gate_cell, args.product_cell), "kind": args.kind,
                "deps": sorted({bind_label(dep, args.gate_cell, args.product_cell) for dep in args.dep}),
                "system_libs": sorted(set(args.system_lib)), "units": units}
    text = json.dumps(document, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    with open(args.out, "wb") as handle:
        handle.write(text.encode("ascii") + b"\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
