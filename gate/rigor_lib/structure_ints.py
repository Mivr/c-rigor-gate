"""`plain-integer-type` and `platform-asserts-missing` (T047, PORT-01; docs/structure.md): integer widths are not portable.

The scanner (structure_scan.declared_types) records the type as the product spelled it, typedefs not resolved, of every
struct or union member, file-scope object, parameter and return type of an external function, and typedef. A spelling
made only of `int`, `long`, `short`, `signed` and `unsigned` is plain: its width differs between ILP32 and LP64 targets.
`int32_t`, `size_t`, `bool`, `char`, enums, aggregates, floating types and pointers are not. A name the product itself
typedefs is followed to what it was defined as (`typedef int count_t;` does not launder `int`); a name from a toolchain
header is not (that is where `int32_t` comes from). `_Atomic(int)` is plain like `int`, and a function declared through
the product's own function typedef (`typedef long getter_t(void); getter_t count;`) returns what the typedef wrote.
Locals cross no layout or ABI boundary and are not read; `main` keeps the signature C17 gives it.

Every graded `c_binary` must have read the gate's `rt/platform.h` (static_asserts on the platform assumptions) from the
gate's own header tree in some unit of its closure (itself and its dependencies, transitively): the scanner's `gate_files`
come from the path the compiler read, never from the include spelling, so a product's own `rt/platform.h` is not it.
Both are errors at every level. Tests and fuzz targets are not graded.
"""

import re

from rigor_lib.findings import finding

PLATFORM_HEADER = "rt/platform.h"
PLAIN_WORDS = frozenset(("int", "long", "short", "signed", "unsigned"))
QUALIFIERS = frozenset(("const", "volatile", "restrict", "__restrict", "__restrict__", "_Atomic"))
TAG_WORDS = frozenset(("struct", "union", "enum"))
WORD = re.compile(r"[A-Za-z_][A-Za-z_0-9]*")
ARRAY = re.compile(r"\[[^\]]*\]")
ATOMIC = re.compile(r"\b_Atomic\s*\(")
DEPTH = 16
BINARY_KINDS = ("c_binary",)


def without_atomic(spelled):
    """clang spells `_Atomic int` as `_Atomic(int)`: those parentheses are the qualifier's, not a function type's."""
    while True:
        found = ATOMIC.search(spelled)
        if found is None:
            return spelled
        depth, end = 1, found.end()
        while end < len(spelled) and depth:
            depth += {"(": 1, ")": -1}.get(spelled[end], 0)
            end += 1
        if depth:
            return spelled
        spelled = spelled[:found.start()] + " " + spelled[found.end():end - 1] + " " + spelled[end:]


def is_plain(spelled, typedefs, depth=0):
    """True when the spelling names `int`, `long`, `short` or `unsigned` in some combination, not behind a pointer."""
    spelled = without_atomic(spelled)
    if "*" in spelled or "(" in spelled or depth > DEPTH:
        return False
    words = [w for w in WORD.findall(ARRAY.sub(" ", spelled)) if w not in QUALIFIERS]
    if not words or words[0] in TAG_WORDS:
        return False
    if all(w in PLAIN_WORDS for w in words):
        return True
    return len(words) == 1 and any(is_plain(t, typedefs, depth + 1) for t in typedefs.get(words[0], ()))


def typedef_map(unit):
    found = {}
    for decl in unit.declared_types:
        if decl.where == "typedef":
            found.setdefault(decl.name, set()).add(decl.type)
    return found


def returned(spelled, typedefs, depth=0):
    """The return types a `return` fact stands for. A function declared through the product's own function typedef
    (`typedef long getter_t(void); getter_t count;`) is spelled with the typedef's name, and so is its later definition:
    its return type is the one the typedef wrote (`long`). Any other spelling stands for itself."""
    words = [w for w in WORD.findall(spelled) if w not in QUALIFIERS]
    if "*" in spelled or "(" in spelled or len(words) != 1 or words[0] not in typedefs or depth > DEPTH:
        return [spelled]
    found = []
    for text in sorted(typedefs[words[0]]):
        head, paren, after = text.partition("(")
        if not paren:
            found += returned(text, typedefs, depth + 1)
        elif head.strip() and not after.lstrip().startswith("*"):
            found.append(head.strip())
    return found or [spelled]


def is_main(decl):
    """`main` has the signature C17 5.1.2.2.1 gives it: `int main(int, char **)` is not a choice of the product."""
    return decl.where in ("return", "param") and decl.name.split("#")[0] == "main"


def plain_findings(graded):
    found = {}
    for label, structure in sorted(graded.items()):
        for unit in structure.units:
            typedefs = typedef_map(unit)
            for decl in unit.declared_types:
                if decl.where == "typedef" or is_main(decl):
                    continue
                spellings = returned(decl.type, typedefs) if decl.where == "return" else [decl.type]
                if any(is_plain(text, typedefs) for text in spellings):
                    found.setdefault((label, decl.file, decl.line, decl.name, decl.where), decl)
    return [finding("plain-integer-type", module=key[0], file=d.file, line=d.line, name=d.name, where=d.where,
                    type=d.type) for key, d in sorted(found.items())]


def closure(graded, label):
    seen, todo = set(), [label]
    while todo:
        current = todo.pop()
        if current in seen or current not in graded:
            continue
        seen.add(current)
        todo.extend(graded[current].deps)
    return seen


def platform_findings(graded):
    found = []
    for label, structure in sorted(graded.items()):
        if structure.kind not in BINARY_KINDS:
            continue
        units = [u for member in closure(graded, label) for u in graded[member].units]
        if not any(PLATFORM_HEADER in unit.gate_files for unit in units):
            found.append(finding("platform-asserts-missing", module=label, header=PLATFORM_HEADER))
    return found


def integer_findings(graded):
    """`graded`: label -> Structure (graded kinds only)."""
    return plain_findings(graded) + platform_findings(graded)
