"""Text scans of C sources for gate `decoupling`: no compiler, the same answer in a grade and in the baseline tool.

`strip` removes comments (and joins line splices); `includes` lists the `#include` operands; `identifiers` the
identifier tokens outside string and character literals; `declarations` cuts a header into its top-level
declarations for the frozen-interface comparison. Nothing here expands a macro or evaluates an `#if`: a
conditional include counts as an include, a name inside `#if 0` as a name (docs/decoupling.md, blind spots).
"""

import re

from rigor_lib import cscan

_INCLUDE = re.compile(r'include%s(?:"([^"\n]+)"|<([^>\n]+)>)' % cscan.SPACE)
_IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z_0-9]*")
_TOKEN = re.compile(r"[A-Za-z_][A-Za-z_0-9]*|[0-9][A-Za-z_0-9.]*|\"(?:[^\"\\\n]|\\.)*\"|'(?:[^'\\\n]|\\.)*'|\S")
_DEFINE = re.compile(r"# (define|undef) ([A-Za-z_][A-Za-z_0-9]*)")


def strip(text, literals=True):
    """The text as the one lexer reads it (`cscan.lex`, #330: trigraphs, splices, header names, the raw text of `#error`),
    every comment one space. Line numbers hold: a block comment keeps its newlines, and a line joined by splices is
    followed by as many empty lines as it joined. `literals=False` also empties string and character literals and drops
    the raw text of an `#error` or `#warning` (no identifier is in it). A NUL is white space, as clang reads it."""
    out, line = [], 1
    for kind, piece, start in cscan.lex(text.replace("\x00", " ")):
        if kind == "newline":
            out.append("\n" * (start + 1 - line))
            line = start + 1
        elif kind in ("comment", "open"):
            out.append(" " + piece)
            line += len(piece)
        elif kind == "literal" and not literals:
            out.append(piece[0] * 2)
        elif kind != "raw" or literals:
            out.append(piece)
    return "".join(out)


def includes(text):
    """The operands of every `#include "x"` and `#include <x>` line, in order (a macro operand is not seen)."""
    found = []
    for line in strip(text).split("\n"):
        directive = cscan.directive_text(line)
        match = None if directive is None else _INCLUDE.match(directive)
        if match:
            found.append(match.group(1) or match.group(2))
    return found


def identifiers(text):
    """Every identifier token outside comments and literals (keywords and macro names included)."""
    return frozenset(_IDENTIFIER.findall(strip(text, literals=False)))


def _is_function_body(tokens):
    """Does the `{` about to be read open a function body? (The declaration so far ends with `)`.)"""
    return bool(tokens) and tokens[-1] == ")"


def declarations(text):
    """[(line, text)]: the top-level declarations of a header, each as its tokens joined by one space.

    A preprocessor line is one declaration (`# define X 1`: runs of blanks folded). Other text is cut at a `;` outside every brace and parenthesis, and
    after the closing brace of a function body. `line` is where the declaration starts.
    """
    found, tokens, start, depth, body = [], [], 0, 0, None

    def close():
        nonlocal tokens, body
        if tokens:
            found.append((start, " ".join(tokens)))
        tokens, body = [], None

    for number, line in enumerate(strip(text).split("\n"), 1):
        words = _TOKEN.findall(line)
        if not words:
            continue
        directive = cscan.directive_text(line)
        if directive is not None and depth == 0 and not tokens:
            # Blanks matter in a directive (`#define M(a)` is not `#define M (a)`): only their runs are folded.
            found.append((number, "# " + " ".join(directive.split())))
            continue
        for word in words:
            if not tokens:
                start = number
            if word in "{(":
                if word == "{" and depth == 0 and _is_function_body(tokens):
                    body = True
                depth += 1
            elif word in "})":
                depth = max(0, depth - 1)
            tokens.append(word)
            if depth == 0 and (word == ";" or (word == "}" and body)):
                close()
    close()
    return found


def defined_name(declaration):
    """The macro a `#define X`/`#undef X` declaration names, or None."""
    match = _DEFINE.match(declaration)
    return match.group(2) if match else None
