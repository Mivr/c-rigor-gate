"""Structure fact scanner. Runs inside Buck2 actions on RE (`rules/structure.bzl`), Python 3.8+ stdlib only.

    structure_scan.py unit --cscan CSCAN --product-cell CELL --product-root DIR --label L --src SRC --out FILE
                           [--system-root R]... [--vendor-marker M]... [--gate-marker M]... -- <clang command>
    structure_scan.py unit --cscan CSCAN --product-cell CELL --product-root DIR --label L --src SRC --out FILE
                           [--system-root R]... --ast AST --include-list FILE
    structure_scan.py combine --cscan CSCAN --gate-cell CELL --product-cell CELL --product-root DIR --label L --kind K
                              [--dep D]... --src S... [--declared F]... --out FILE UNIT.json...

`--cscan` is the fact scanner (`cscan.py`), which holds the one output-layout walk (`OutputRoot`: a file is the gate's
only under the action's real `buck-out/<version>`, read from `--out`), the label binding (`bind_label`, #317) and the one
path helper (`ProductRoot`, #402: a source of the module's cell, handed by its path from the project root, is named by its
product-relative path; any other path that is neither the toolchain's nor of the output root stops the scan).

`unit` runs the module's exact compile command (the argsfile Buck2 itself uses) with
`-Xclang -ast-dump=json -fsyntax-only -H` on one source and reduces clang's JSON AST to facts. It reports
numbers and edges, never verdicts (the decision is `rigor structure`). Any doubt (a location that does not
fit the file, a function the walk could not account for) exits non-zero and fails the build.

Locations. `#line` and `# N "file"` change the *presumed* file and line; the JSON dump also carries the
*actual* buffer name and byte offset. Only the latter are used: every line number is computed here from the
offset and the bytes of the real file, and cross-checked against the dump's own `line` attributes. A node
spelled inside a macro has two locations (where the text is written, where it expands): the body extent is the
larger of the two, and the function is flagged `macro`.

Per function (a definition outside the toolchain's own headers): where it is, the lines of its body (`{` line to
`}` line), parameters, deepest nesting of control statements and blocks, cyclomatic count, statement count, the
direct calls (callee key, expanded macros included, a `cleanup` attribute counts as a call), every call through
a value (`indirect`), and for a direct call whether a function or function-pointer value is passed along (`fp_args`).
Types (T063): each function carries its canonical function `type` and the `type` of each call through a value and
of each address taken; every place a function pointer may change type is a `conversion` (cast, union, copy,
va_arg) naming the function types involved, per function and per unit. See `Types` and docs/structure.md.
Per unit: every file the compiler read outside the toolchain (lines, bytes, longest line), and every reference to
a function that is not the callee of a call (`refs`: its address is taken).

Keys name a function: the link name (`mangledName`: an `__asm__("x")` label, or the aliasee of an `alias`
attribute) for external linkage; `static:FILE:NAME` for a static function (FILE where it is defined).
"""

import argparse
import bisect
import json
import os
import re
import subprocess
import sys
import threading

SCHEMA = 1
BODY_KINDS = {"IfStmt": 1, "WhileStmt": 1, "ForStmt": 4, "DoStmt": 0, "SwitchStmt": 1}
CONTROL = ("IfStmt", "WhileStmt", "ForStmt", "DoStmt", "SwitchStmt")
DECISIONS = ("IfStmt", "WhileStmt", "ForStmt", "DoStmt", "CaseStmt", "ConditionalOperator",
             "BinaryConditionalOperator", "GotoStmt", "IndirectGotoStmt")
PEEL_CAST = ("ImplicitCastExpr", "ParenExpr", "CStyleCastExpr")
_VOLATILE_SEGMENT = re.compile(r"^[0-9a-f]{16}$")
_INCLUDE_LINE = re.compile(r"^(\.+) (.+)$")


QUALIFIERS = frozenset(("const", "volatile", "restrict", "__restrict", "__restrict__", "_Atomic"))
INT_WORDS = frozenset(("unsigned", "signed", "short", "long", "int", "char"))
TYPE_WORDS = INT_WORDS | QUALIFIERS | frozenset(("void", "float", "double", "_Bool", "_Complex", "struct", "union",
                                                 "enum", "__int128", "__builtin_va_list"))
TOKEN = re.compile(r"[A-Za-z_][A-Za-z_0-9]*|\.\.\.|[0-9]+|\S")
_ATTRIBUTE = re.compile(r"__attribute__\s*\(\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\)\)")
_UNNAMED = re.compile(r"\((?:unnamed|anonymous)[^()]*\)")
SAFE_CASTS = frozenset(("FunctionToPointerDecay", "LValueToRValue", "ArrayToPointerDecay", "NullToPointer",
                        "ToVoid", "BuiltinFnToFnPtr"))
COPIERS = frozenset(("memcpy", "memmove", "memcpy_s", "bcopy", "__builtin_memcpy", "__builtin_memmove",
                     "__memcpy_chk", "__memmove_chk", "__builtin___memcpy_chk", "__builtin___memmove_chk"))


def int_token(words):
    """One token for a run of integer keywords (`long unsigned int` and `unsigned long` are the same type)."""
    unsigned = "unsigned" in words
    if "char" in words:
        return "unsigned_char" if unsigned else ("signed_char" if "signed" in words else "char")
    longs = words.count("long")
    base = "short" if "short" in words else "long_long" if longs >= 2 else "long" if longs else "int"
    return ("unsigned_" if unsigned else "") + base


class Types:
    """Canonical function types from clang's type spellings.

    The dump prints a type with its typedefs resolved at the top only (`desugaredQualType`); a typedef inside a
    parameter list stays a name. So every typedef of the translation unit is expanded here (a name defined two
    ways is unknown), qualifiers are dropped (looser, so safe), integer spellings are unified, and `enum X` is
    the token `enum` (compatible with any integer type, C11 6.7.2.2p4). A canonical function type is its tokens
    joined by single spaces, `RET ( P , P )`: no parameter names, no pointer. Anything this cannot read is None:
    unknown, which the decision treats as matching everything."""

    def __init__(self, root):
        self.typedefs = {}
        self.records = {}
        stack = [root]
        while stack:
            node = stack.pop()
            kind = node.get("kind")
            if kind == "TypedefDecl" and node.get("name"):
                under = node.get("type", {}).get("qualType")
                known = self.typedefs.get(node["name"], under)
                self.typedefs[node["name"]] = under if known == under else None
            elif kind == "RecordDecl" and node.get("completeDefinition") and node.get("name"):
                key = "%s %s" % (node.get("tagUsed", "struct"), node["name"])
                self.records.setdefault(key, []).extend(self.members(node))
            stack.extend(children(node))
        self.busy = set()

    def members(self, record):
        """The members of a record: a type text each, or, for a member whose type is an unnamed struct or union
        (the declaration just before the field), the list of that record's members."""
        items, pending = [], []
        for child in children(record):
            if child.get("kind") == "RecordDecl" and not child.get("name") and child.get("completeDefinition"):
                pending.append(child)
            elif child.get("kind") == "FieldDecl":
                text = child.get("type", {}).get("qualType", "")
                if _UNNAMED.search(text) and "*" not in text and pending:
                    items.append(self.members(pending.pop(0)))
                else:
                    items.append(text)
        return items

    def item_types(self, item):
        """The function types of one member (see `members`); None = cannot tell."""
        if isinstance(item, str):
            return self.function_types(item, True)
        found = []
        for sub in item:
            part = self.item_types(sub)
            if part is None:
                return None
            found += part
        return sorted(set(found))

    def tokens(self, text):
        """The type's tokens with typedefs expanded, or None."""
        text = _UNNAMED.sub(" __anon__ ", _ATTRIBUTE.sub(" ", text))
        toks = [t for t in (TOKEN.findall(text) or []) if t not in QUALIFIERS]
        for _ in range(200):
            at = self.next_typedef(toks)
            if at is None:
                break
            toks = self.expand(toks, at)
            if toks is None:
                return None
        else:
            return None
        return self.unify(toks)

    def next_typedef(self, toks):
        for i, tok in enumerate(toks):
            if tok in TYPE_WORDS or not (tok[0].isalpha() or tok[0] == "_") or (i and toks[i - 1] in ("struct", "union", "enum")):
                continue
            if tok in self.typedefs:
                return i
        return None

    def expand(self, toks, i):
        under = self.typedefs[toks[i]]
        if under is None:
            return None
        under = [t for t in TOKEN.findall(_ATTRIBUTE.sub(" ", under)) if t not in QUALIFIERS]
        j = i + 1
        while j < len(toks) and toks[j] == "*":
            j += 1
        stars = ["*"] * (j - i - 1)
        if "[" in under:
            return None
        if "(" not in under:
            return toks[:i] + under + stars + toks[j:]
        k = under.index("(")
        if under[k + 1:k + 3] == ["*", ")"]:                  # a function pointer: the stars go inside
            return toks[:i] + under[:k + 2] + stars + under[k + 2:] + toks[j:]
        if stars and under[k + 1] != "*":                      # a function type: `fn_t *` is a pointer
            return toks[:i] + under[:k] + ["(", "*"] + stars[1:] + [")"] + under[k:] + toks[j:]
        return None

    def unify(self, toks):
        out, run, tag = [], [], False
        for tok in toks + [None]:
            if tok in INT_WORDS:
                run.append(tok)
                continue
            if run:
                out.append(int_token(run))
                run = []
            if tok is None:
                break
            if tag:                                   # the tag of `enum X` is dropped
                tag = False
                if out[-1] == "enum" and tok[0].isalpha():
                    continue
            tag = tok == "enum"
            out.append(tok)
        return out

    def function(self, text, pointer):
        """Canonical function type of a function (pointer=False) or of a pointer to one (pointer=True), or None."""
        toks = self.tokens(text)
        if toks is None or "(" not in toks or "[" in toks or "__anon__" in toks:
            return None
        k = toks.index("(")
        ret, rest = toks[:k], toks[k:]
        if pointer:
            if rest[:4] != ["(", "*", ")", "("]:
                return None
            rest = rest[3:]
        elif rest[1:2] == ["*"]:
            return None
        depth = 0
        for at, tok in enumerate(rest):
            depth += (tok == "(") - (tok == ")")
            if depth < 0 or (depth == 0 and at != len(rest) - 1):
                return None
        if not ret or depth != 0 or rest[-1] != ")":
            return None
        return " ".join(ret + rest)

    def function_types(self, text, deep):
        """The function types a value of type `text` holds: a function pointer (behind any pointer or array
        levels), and with `deep` a struct or union by value (its members, nested). None = cannot tell."""
        toks = self.tokens(text)
        if toks is None:
            return None
        if "(" in toks:
            k = toks.index("(")
            e = k + 1
            while e < len(toks) and (toks[e] in ("*", "[", "]") or toks[e].isdigit()):
                e += 1
            if e == k + 1 or e >= len(toks) or toks[e] != ")" or toks[k + 1] != "*":
                return None
            found = self.function(" ".join(toks[:k + 1] + ["*", ")"] + toks[e + 1:]), True)
            return None if found is None else [found]
        while toks and (toks[-1] in ("]", "[") or toks[-1].isdigit()):
            toks.pop()
        if not deep or "*" in toks or toks[:1] not in (["struct"], ["union"]):
            return []
        return self.record_types(" ".join(toks[:2]))

    def record_types(self, name):
        if name.endswith("__anon__"):
            return None
        if name in self.busy or name not in self.records:
            return []
        self.busy.add(name)
        found = []
        for field in self.records[name]:
            part = self.item_types(field)
            if part is None:
                found = None
                break
            found += part
        self.busy.discard(name)
        return None if found is None else sorted(set(found))


# Pointer casts (docs/structure.md, `pointer-cast`): what an explicit cast does to a pointer, from clang's cast kind
# and the canonical tokens of the two types. Allowed anywhere (no fact): a cast to `void *` or a byte pointer (reading an
# object through a byte pointer is defined) and casts clang calls NoOp. Facts, with the class that names them:
#   byte-to-object, unrelated-object, function-pointer, pointer-to-integer, integer-to-pointer, unknown-pointer.
BYTES = (("char",), ("signed_char",), ("unsigned_char",))
CAST_KINDS = ("BitCast", "IntegralToPointer", "PointerToIntegral")
POINTER_CAST_KINDS = ("byte-to-object", "unrelated-object", "function-pointer", "pointer-to-integer", "integer-to-pointer",
         "unknown-pointer")


def _pointee(toks):
    """The tokens a pointer type points to, or None when `toks` is not a pointer (a function pointer: None too)."""
    if toks and toks[-1] == "*" and "(" not in toks:
        return toks[:-1]
    return None


def _function_pointer(toks):
    """`RET ( * ) ( PARAMS )`: a close parenthesis directly followed by an open one."""
    return any(x == ")" and y == "(" for x, y in zip(toks, toks[1:]))


def _plain(pointee):
    """void or a byte type: the pointees a cast may start from or end at without a finding."""
    return tuple(pointee) == ("void",) or tuple(pointee) in BYTES


def classify_cast(types, cast_kind, src, dst):
    """-> one of POINTER_CAST_KINDS, or None when the cast is fine (or not a pointer cast)."""
    if cast_kind == "IntegralToPointer":
        return "integer-to-pointer"
    if cast_kind == "PointerToIntegral":
        return "pointer-to-integer"
    if cast_kind != "BitCast":
        return None
    a, b = types.tokens(src), types.tokens(dst)
    if a is None or b is None:
        return "unknown-pointer"
    if _function_pointer(a) or _function_pointer(b):
        return "function-pointer"
    if "(" in a or "(" in b:
        return "unrelated-object"   # a pointer to an array
    pa, pb = _pointee(a), _pointee(b)
    if pa is None or pb is None:
        return None   # a bit cast of something that is not a pointer pair (vectors): no pointer is converted
    if _plain(pb):
        return None
    if _plain(pa):
        return "byte-to-object"
    return "unrelated-object" if pa != pb else None


# `unchecked-narrowing-cast` (docs/structure.md; structure_intcasts): `classify_int_cast` is pure: it gets the cast node
# and the type resolver, and returns one of INT_CAST_KINDS or None when the cast loses nothing (a widening, or an
# integer constant written in the source that fits the target). Sizes are those of the gate's targets (LP64: `long`
# is 64 bits); `char` is taken as signed, as the plain-char rule already forbids relying on it. It stands in this
# file because the scanner is the one file Buck2 hands to its action (rules/structure.bzl).
INT_CAST_KINDS = ("narrowing", "float-to-int", "to-enum", "to-bool", "unknown-int")
INT_CAST_NODES = ("IntegralCast", "FloatingToIntegral", "IntegralToBoolean", "FloatingToBoolean")

# type token (structure_scan.int_token) -> (bits, signed)
INT_TYPES = {"_Bool": (1, False), "char": (8, True), "signed_char": (8, True), "unsigned_char": (8, False),
             "short": (16, True), "unsigned_short": (16, False), "int": (32, True), "unsigned_int": (32, False),
             "long": (64, True), "unsigned_long": (64, False), "long_long": (64, True),
             "unsigned_long_long": (64, False)}
ENUM_BITS = (32, False)   # an `enum X` token: the tag is dropped, the width is that of an int


def _shape(tokens):
    """(bits, signed) of an integer or enum type from its tokens, or None."""
    if tokens is None or len(tokens) != 1:
        return None
    if tokens[0] == "enum":
        return ENUM_BITS
    return INT_TYPES.get(tokens[0])


def _literal(node):
    """The value of an integer constant written in the source (a literal, with an optional sign), or None."""
    sign = 1
    while isinstance(node, dict):
        kind = node.get("kind")
        inner = [c for c in node.get("inner", []) if isinstance(c, dict)]
        if kind in ("ParenExpr", "ImplicitCastExpr") and len(inner) == 1:
            node = inner[0]
        elif kind == "UnaryOperator" and node.get("opcode") in ("-", "+") and len(inner) == 1:
            sign = -sign if node.get("opcode") == "-" else sign
            node = inner[0]
        elif kind in ("IntegerLiteral", "CharacterLiteral"):
            try:
                return sign * int(node.get("value"))
            except (TypeError, ValueError):
                return None
        else:
            return None
    return None


def _fits(value, shape):
    bits, signed = shape
    if bits == 1:
        return value in (0, 1)
    low, high = (-(1 << (bits - 1)), (1 << (bits - 1)) - 1) if signed else (0, (1 << bits) - 1)
    return low <= value <= high


def classify_int_cast(types, node, source):
    """-> one of INT_CAST_KINDS, or None. `node` is a CStyleCastExpr, `source` its operand."""
    cast = node.get("castKind")
    if cast not in INT_CAST_NODES:
        return None
    target = types.tokens(spelled(node))
    value = _literal(source)
    if cast == "FloatingToIntegral":
        return "float-to-int"
    if cast == "FloatingToBoolean":
        return "to-bool"
    origin = types.tokens(spelled(source))
    if target == ["enum"]:
        # Clang makes a cast to the operand's own enum type a NoOp, so an IntegralCast to an enum is from an integer or
        # from another enum type: either can make a value no enumerator of the target has (UB-05).
        return "to-enum"
    if cast == "IntegralToBoolean":
        return None if value in (0, 1) else "to-bool"
    dst, src = _shape(target), _shape(origin)
    if dst is None or src is None:
        return "unknown-int"
    if value is not None and _fits(value, dst):
        return None
    return "narrowing" if dst[0] < src[0] else None


class ScanError(Exception):
    """The scan cannot be trusted; the action fails."""


def load_cscan(path=None):
    """The fact scanner module, which holds the one output-layout walk and label binding of the gate (`OutputRoot`,
    `vendor_tail`, `bind_label`; #317): imported by the gate, loaded from `path` (`--cscan`) by the structure actions,
    where each source file lies in a directory of its own. There is no second copy here."""
    if path is None:
        from rigor_lib import cscan
        return cscan
    import importlib.util
    spec = importlib.util.spec_from_file_location("cscan", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def display_file(path):
    """A path with Buck's configuration hashes removed, so facts do not depend on them."""
    if "/buck-headers/" in path:
        return path.split("/buck-headers/", 1)[1]
    parts = os.path.normpath(path).split("/")
    return "/".join("~" if _VOLATILE_SEGMENT.match(part) else part for part in parts)


class SourceFile:
    """The bytes of one real file: line lookup from byte offsets."""

    def __init__(self, data):
        self.data = data
        self.size = len(data)
        self.newlines = [i for i, byte in enumerate(data) if byte == 10]
        ends = [-1] + self.newlines + ([] if data.endswith(b"\n") or not data else [len(data)])
        self.lines = len(ends) - 1
        self.longest = max((b - a - 1 for a, b in zip(ends, ends[1:])), default=0)

    def line(self, offset):
        if not 0 <= offset <= self.size:
            raise ScanError("offset %d is outside a file of %d bytes" % (offset, self.size))
        return bisect.bisect_left(self.newlines, offset) + 1


class Files:
    """`system_roots` are the toolchain's own header directories; `vendor_markers` are path prefixes (after the action's
    real output root `buck-out/<version>`, see `cscan.vendor_tail`) of gate-owned third-party libraries
    (`/art/<gate cell>/third_party/`). Code in either is not the product's. `output_root` is that root
    (`cscan.OutputRoot`, from the action's `--out`); `cscan` the scanner module that holds the walk. `gate_markers`
    (`--gate-marker`) name the header trees of the gate's own libraries; their text is reported like the product's, except
    that a cast written there is the gate's (T069: the checked conversions of `rt/conv.h`, `Measure.int_cast`)."""

    def __init__(self, system_roots, vendor_markers=(), gate_markers=(), output_root=None, cscan=None, *, product_cell,
                 product_root):
        self.roots = [os.path.normpath(root) + "/" for root in system_roots]
        self.product_cell = product_cell   # the cell of the module being scanned (#361)
        self.vendor = list(vendor_markers)
        self.gate = [marker for marker in gate_markers if marker]
        self.cscan = load_cscan() if cscan is None else cscan
        self.output_root = self.cscan.OutputRoot.of_working_directory() if output_root is None else output_root
        # The module's cell directory as Buck2 renders it for the action (`--product-root`, #402): `cscan.ProductRoot`,
        # the one helper that turns a path the compiler was handed into a product-relative one.
        self.product_root = self.cscan.ProductRoot(product_root, product_cell, self.output_root.base)
        self.cache = {}

    def show(self, name):
        """How a fact names a file the compiler read (#402): the compiler's own text, a toolchain or vendored header and a
        file of the action's output root as `display_file` writes them; any other file only as a source of the module's
        cell, by its product-relative path (`cscan.ProductRoot.relative`), else the scan stops (`cscan.PathRefused`)."""
        if name.startswith("<") or self.is_system(name) or self.output_root.tree(name) is not None:
            return display_file(name)
        return display_file(self.product_root.relative(name))

    def vendor_tail(self, name):
        return self.cscan.vendor_tail(name, self.vendor, self.output_root)

    def is_gate(self, name):
        """True when the compiler read `name` from the gate's own header trees (T047): a cell other than the product's,
        or (the gate being the root cell) a tree that starts, right after the output kind, with a `--gate-marker`
        (`/<cell>/<package>/__<name>__/`). Never decided by the file name: `cscan.is_gate_path` under the action's real
        output root (#317), the one walk."""
        return self.cscan.is_gate_path(name, self.product_cell, self.gate, self.output_root)

    def is_system(self, name):
        if name.startswith("<"):
            return True
        norm = os.path.normpath(name) + "/"
        return any(norm.startswith(root) for root in self.roots) \
            or self.vendor_tail(name) is not None

    def vendor_lib(self, name):
        """The directory name of the gate-owned third-party library a file belongs to (`mbedtls` for
        `.../art/<cell>/third_party/mbedtls/...`), or None."""
        lib = self.vendor_tail(name)
        return (lib.split("/")[0] or None) if lib is not None else None

    def get(self, name):
        """SourceFile of a real file, or None for `<scratch space>`, `<built-in>` and the like."""
        if name.startswith("<"):
            return None
        if name not in self.cache:
            try:
                with open(name, "rb") as handle:
                    self.cache[name] = SourceFile(handle.read())
            except OSError as exc:
                raise ScanError("cannot read %s: %s" % (name, exc)) from exc
        return self.cache[name]


class Place:
    """A resolved location: `spelling` and `expansion` are (file, line, offset) or None; plain code has both equal."""

    def __init__(self, spelling, expansion, macro):
        self.spelling = spelling
        self.expansion = expansion
        self.macro = macro


class Annotator:
    """Walks the dump in clang's print order (loc, range.begin, range.end, then inner), because a file
    name is only printed when it differs from the previous location printed."""

    def __init__(self, files):
        self.files = files
        self.current = ""
        self.main_seen = set()

    def bare(self, loc):
        if "file" in loc:
            self.current = loc["file"]
        self.main_seen.add(self.current)
        offset = loc.get("offset")
        if offset is None:
            return None
        source = self.files.get(self.current)
        line = source.line(offset) if source is not None else None
        if source is not None and "line" in loc and loc["line"] != line:
            raise ScanError("%s: the dump says line %s for offset %d, the file says %d"
                            % (self.current, loc["line"], offset, line))
        return (self.current, line, offset)

    def place(self, loc):
        if not isinstance(loc, dict) or not loc:
            return None
        if "spellingLoc" in loc or "expansionLoc" in loc:
            spelling = self.bare(loc["spellingLoc"]) if "spellingLoc" in loc else None
            expansion = self.bare(loc["expansionLoc"]) if "expansionLoc" in loc else None
            return Place(spelling, expansion or spelling, True)
        here = self.bare(loc)
        return Place(here, here, False) if here else None

    def visit(self, node):
        if not isinstance(node, dict) or not node:
            return
        if "loc" in node:
            node["_loc"] = self.place(node["loc"])
        if "range" in node:
            rng = node["range"]
            node["_begin"] = self.place(rng.get("begin"))
            node["_end"] = self.place(rng.get("end"))
        for child in node.get("inner", []):
            self.visit(child)


def children(node):
    return [c for c in node.get("inner", []) if isinstance(c, dict)]


def collect_decls(root):
    """Union-find over `previousDecl`, so every redeclaration of a function is one group."""
    parent = {}
    nodes = {}

    def find(i):
        while parent.setdefault(i, i) != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    stack = [root]
    while stack:
        node = stack.pop()
        if node.get("kind") == "FunctionDecl" and "id" in node:
            find(node["id"])
            nodes.setdefault(node["id"], node)
            if node.get("previousDecl"):
                parent[find(node["id"])] = find(node["previousDecl"])
        stack.extend(children(node))
    groups = {}
    for ident, node in nodes.items():
        groups.setdefault(find(ident), []).append(node)
    return find, groups


def body_of(node):
    for child in children(node):
        if child.get("kind") == "CompoundStmt":
            return child
    return None


class Resolver:
    """decl id -> key of the function it names (see the module docstring)."""

    def __init__(self, root, files):
        self.files = files
        self.find, self.groups = collect_decls(root)
        self.keys = {}
        self.types = Types(root)

    def key_of(self, decl):
        """`decl` is a node or the `referencedDecl` stub of a DeclRefExpr."""
        ident = decl.get("id")
        group_id = self.find(ident) if ident is not None else None
        if group_id in self.keys:
            return self.keys[group_id]
        members = self.groups.get(group_id, [])
        key = self.compute(decl, members)
        if group_id is not None:
            self.keys[group_id] = key
        return key

    def compute(self, decl, members):
        name = decl.get("name", "")
        if not members:
            return name
        static = any(m.get("storageClass") == "static" for m in members)
        defined = [m for m in members if body_of(m) is not None]
        if static:
            if not defined:
                return "static:?:" + name
            return "static:%s:%s" % (self.definition_file(defined[0]), name)
        for member in members:
            for child in children(member):
                if child.get("kind") == "AliasAttr" and isinstance(child.get("aliasee"), str):
                    return child["aliasee"]
        for member in defined + members:
            if member.get("mangledName"):
                return member["mangledName"]
        return name

    def vendor_lib(self, decl):
        """The gate-owned third-party library that declares this function (T106), or None. A function the
        product declares itself is never taken for a library's."""
        ident = decl.get("id")
        for member in self.groups.get(self.find(ident) if ident is not None else None, []):
            place = member.get("_loc")
            lib = self.files.vendor_lib(place.expansion[0]) if place is not None and place.expansion else None
            if lib:
                return lib
        return None

    def definition_file(self, node):
        place = node.get("_loc")
        if place is None or place.expansion is None:
            raise ScanError("function %s has no location" % node.get("name"))
        return self.files.show(place.expansion[0])


def peel(expr):
    """Look through parentheses, casts, `*` and `&` for the named function a call really goes to."""
    while isinstance(expr, dict):
        kind = expr.get("kind")
        inner = children(expr)
        if kind in PEEL_CAST or (kind == "UnaryOperator" and expr.get("opcode") in ("*", "&")):
            if len(inner) != 1:
                return expr
            expr = inner[0]
        else:
            return expr
    return expr


def is_null_constant(node):
    """A null pointer constant (`0`, `(void *)0`, `NULL`): converting it to a function pointer type is fine."""
    while isinstance(node, dict):
        if node.get("castKind") == "NullToPointer" or (node.get("kind") == "IntegerLiteral" and node.get("value") == "0"):
            return True
        inner = children(node)
        if node.get("kind") not in ("ParenExpr", "ImplicitCastExpr", "CStyleCastExpr") or len(inner) != 1:
            return False
        node = inner[0]
    return False


def is_function_ref(node):
    ref = node.get("referencedDecl") if node.get("kind") == "DeclRefExpr" else None
    return ref if isinstance(ref, dict) and ref.get("kind") == "FunctionDecl" else None


def spelled(node):
    """The type text of a node (a declaration or an expression): the top-level desugared spelling when given."""
    typ = node.get("type", {})
    return typ.get("desugaredQualType") or typ.get("qualType", "")


def pointer_typed(node):
    typ = node.get("type", {})
    return "(*" in typ.get("qualType", "") or "(*" in typ.get("desugaredQualType", "")


# Side effects per full expression (T043; docs/structure.md `multiple-side-effects`). A side-effect operator is an
# assignment, a compound assignment, `++` or `--`. Every expression that is not part of a bigger expression is one
# full expression (expression statement, condition, third clause of a `for`, declarator initialiser, `return` value).
# Facts, each with the place of the full expression: `multiple` (more than one operator in it) and `condition` (one in
# a condition of `if`/`while`/`do`/`for`, a call argument or an operand of `&&`, `||`, `?:`). Not recursive; a
# statement expression's statements are full expressions of their own.
SIDE_EFFECT_OPS = ("++", "--")
GUARDING = ("&&", "||")
CONDITION_SLOT = {"IfStmt": 0, "WhileStmt": 0, "DoStmt": 1, "ForStmt": 2}
SELECTING = ("ConditionalOperator", "BinaryConditionalOperator")


def is_expression(node):
    return node.get("kind", "").endswith(("Expr", "Operator", "Literal"))


def is_side_effect(node):
    kind = node.get("kind")
    if kind == "CompoundAssignOperator":
        return True
    if kind == "BinaryOperator":
        return node.get("opcode") == "="
    return kind == "UnaryOperator" and node.get("opcode") in SIDE_EFFECT_OPS


def guards(node):
    """Do the operands of this node sit in a conditional or order-unspecified place?"""
    kind = node.get("kind")
    return kind in SELECTING or (kind == "BinaryOperator" and node.get("opcode") in GUARDING)


def parts(node, guarded):
    """-> [(child, guarded)] of an expression node: the arguments of a call are guarded, the callee is not."""
    inner = [c for c in node.get("inner", []) if isinstance(c, dict) and c]
    if node.get("kind") == "CallExpr" and inner:
        return [(inner[0], guarded)] + [(c, True) for c in inner[1:]]
    return [(c, guarded or guards(node)) for c in inner]


def count_effects(root):
    """-> (side-effect operators, any of them guarded, statements of nested statement expressions)."""
    count, guarded_any, nested = 0, False, []
    stack = [(root, False)]
    while stack:
        node, guarded = stack.pop()
        if node.get("kind") == "StmtExpr":
            nested += [c for c in node.get("inner", []) if isinstance(c, dict) and c]
            continue
        if is_side_effect(node):
            count += 1
            guarded_any = guarded_any or guarded
        stack.extend(parts(node, guarded))
    return count, guarded_any, nested


def side_effects(body, site):
    """-> sorted list of {"file", "line", "kind"} for a function body; `site(node)` gives {"file", "line"}."""
    found = {}
    work = [(body, None, 0)]
    while work:
        node, parent, index = work.pop()
        if not isinstance(node, dict) or not node:
            continue
        if not is_expression(node):
            work += [(c, node, i) for i, c in enumerate(node.get("inner", []))]
            continue
        count, guarded, nested = count_effects(node)
        work += [(c, None, 0) for c in nested]
        in_condition = parent is not None and CONDITION_SLOT.get(parent.get("kind")) == index
        kinds = []
        if count > 1:
            kinds.append("multiple")
        if count and (guarded or in_condition):
            kinds.append("condition")
        for kind in kinds:
            place = site(node)
            found[(place["file"], place["line"], kind)] = {"file": place["file"], "line": place["line"], "kind": kind}
    return [found[key] for key in sorted(found)]


# Plain `char` facts (T048; docs/structure.md `plain-char-arithmetic`). Plain `char` may hold text and be passed to
# calls, but may not be an operand of arithmetic, a relational comparison, a shift or an array index, nor be
# converted to a wider integer type. Decided from the computed types of the AST. Facts: file, line and `context`
# (`arithmetic`, `comparison`, `shift`, `index`, `conversion`). `==` and `!=` against an ASCII constant or another
# plain `char` are allowed (the answer cannot depend on signedness), and so is a plain `char` passed as a call argument.
CHAR_ARITHMETIC = ("+", "-", "*", "/", "%", "&", "|", "^")
CHAR_RELATIONAL = ("<", ">", "<=", ">=")
CHAR_SHIFTS = ("<<", ">>")
CHAR_EQUALITY = ("==", "!=")
CHAR_WIDER = ("short", "unsigned short", "int", "unsigned int", "long", "unsigned long", "long long",
              "unsigned long long")
CHAR_QUALIFIERS = ("const ", "volatile ", "restrict ")


def char_type_name(node):
    """The type of an expression after typedef expansion and without qualifiers."""
    typ = node.get("type") or {}
    name = typ.get("desugaredQualType") or typ.get("qualType") or ""
    for word in CHAR_QUALIFIERS:
        name = name.replace(word, "")
    return name.strip()


def char_is_plain(node):
    return isinstance(node, dict) and char_type_name(node) == "char"


def char_kids(node):
    return [c for c in node.get("inner", []) if isinstance(c, dict) and c]


def char_bare(node):
    """Strip parentheses and implicit casts."""
    while node.get("kind") in ("ParenExpr", "ImplicitCastExpr") and char_kids(node):
        node = char_kids(node)[0]
    return node


def char_ascii_constant(node):
    node = char_bare(node)
    if node.get("kind") == "CharacterLiteral":
        return isinstance(node.get("value"), int) and 0 <= node["value"] < 0x80
    if node.get("kind") == "IntegerLiteral":
        try:
            return 0 <= int(node.get("value")) < 0x80
        except (TypeError, ValueError):
            return False
    return False


def char_operator_context(parent, node):
    """The context of a widening of `node` (a plain char) that sits under `parent`, or None when it is allowed."""
    kind = parent.get("kind") if parent else None
    if kind == "CallExpr":
        return None
    if kind == "ArraySubscriptExpr":
        return "index"
    if kind in ("BinaryOperator", "CompoundAssignOperator"):
        op = parent.get("opcode", "")
        base = op[:-1] if kind == "CompoundAssignOperator" else op
        return char_binary_context(parent, node, base)
    if kind == "UnaryOperator" and parent.get("opcode") in ("-", "+", "~"):
        return "arithmetic"
    return "conversion"


def char_binary_context(parent, node, op):
    if op in CHAR_ARITHMETIC:
        return "arithmetic"
    if op in CHAR_SHIFTS:
        return "shift"
    if op in CHAR_RELATIONAL:
        return "comparison"
    if op in CHAR_EQUALITY:
        other = [c for c in char_kids(parent) if char_bare(c) is not char_bare(node)]
        if len(other) == 1 and (char_ascii_constant(other[0]) or char_is_plain(char_bare(other[0]))):
            return None
        return "comparison"
    return "conversion"


def char_widening(node):
    """Is `node` a cast of a plain char to a wider integer type?"""
    if node.get("kind") not in ("ImplicitCastExpr", "CStyleCastExpr") or node.get("castKind") != "IntegralCast":
        return False
    inner = char_kids(node)
    return bool(inner) and char_is_plain(inner[0]) and char_type_name(node) in CHAR_WIDER


def char_direct_context(node):
    """Uses of a plain char that change it in place, with no cast in the tree."""
    if node.get("kind") == "ArraySubscriptExpr":
        return "index" if any(char_is_plain(c) for c in char_kids(node)) else None
    if node.get("kind") == "UnaryOperator" and node.get("opcode") in ("++", "--"):
        inner = char_kids(node)
        return "arithmetic" if inner and char_is_plain(inner[0]) else None
    if node.get("kind") == "CompoundAssignOperator":
        inner = char_kids(node)
        if inner and char_is_plain(inner[0]):
            return char_binary_context(node, inner[0], node.get("opcode", "")[:-1])
    return None


def char_uses(body, site):
    """-> sorted list of {"file", "line", "context"} for a function body; `site(node)` gives {"file", "line"}."""
    found = {}
    stack = [(body, None)]
    while stack:
        node, parent = stack.pop()
        context = char_direct_context(node)
        if context is None and char_widening(node):
            context = char_operator_context(parent, node)
        if context is not None:
            place = site(node)
            found[(place["file"], place["line"], context)] = {"file": place["file"], "line": place["line"],
                                                               "context": context}
        stack.extend((c, node) for c in char_kids(node))
    return [found[key] for key in sorted(found)]


class Measure:
    """Everything about one function body, from its AST."""

    def __init__(self, resolver, files):
        self.resolver = resolver
        self.files = files
        self.callee_nodes = set()
        self.conversions = {}
        self.pointer_casts = {}
        self.int_casts = {}
        self.unions = {}
        self.tagged = set()

    def run(self, func):
        self.calls = {}
        self.indirect = []
        self.refs = []
        self.cyclomatic = 1
        self.statements = 0
        self.nesting = 0
        body = body_of(func)
        begin = body.get("_begin")
        self.home = begin.expansion[0] if begin is not None and begin.expansion else None
        self.foreign = False
        self.walk(body, 0, True, None, 0)
        return self

    def site(self, node):
        place = node.get("_begin")
        if place is None or place.expansion is None:
            if node.get("kind") != "CallExpr":
                return {"file": "unknown", "line": 0}
            raise ScanError("a call without a location")
        file, line, _ = place.expansion
        return {"file": self.files.show(file), "line": line}

    def call(self, node):
        inner = children(node)
        if not inner:
            raise ScanError("a call without a callee")
        callee = peel(inner[0])
        ref = is_function_ref(callee) if isinstance(callee, dict) else None
        args = inner[1:]
        if ref is None:
            site = self.site(node)
            site["type"] = self.resolver.types.function(spelled(inner[0]), True)
            self.indirect.append(site)
            return
        self.callee_nodes.add(id(callee))
        fp_args = any(is_function_ref(peel(a)) is not None or pointer_typed(a) for a in args)
        to = self.resolver.key_of(ref)
        entry = self.calls.setdefault((to, fp_args), {"to": to, "fp_args": fp_args,
                                                      "line": self.site(node)["line"]})
        entry["line"] = min(entry["line"], self.site(node)["line"])
        lib = self.resolver.vendor_lib(ref)
        if lib:
            self.vendor_call(entry, lib, args)

    def vendor_call(self, entry, lib, args):
        """A call into a gate-owned vendored library (T106): which functions it hands over (any function named
        inside an argument: directly, in an initialiser, in a compound literal), and whether an argument of
        function-pointer type is a value the scanner cannot name (a variable, a table element, a call result:
        then the decision keeps the conservative rule for this call)."""
        passes, opaque = set(), False
        for arg in args:
            self.named_functions(arg, passes)
            opaque = opaque or (pointer_typed(arg) and not is_null_constant(arg)
                                and is_function_ref(peel(arg)) is None)
        entry["lib"] = lib
        entry["passes"] = sorted(passes | set(entry.get("passes", [])))
        entry["opaque"] = opaque or entry.get("opaque", False)

    def named_functions(self, node, found):
        stack = [node]
        while stack:
            item = stack.pop()
            if not isinstance(item, dict):
                continue
            ref = is_function_ref(item)
            if ref is not None:
                found.add(self.resolver.key_of(ref))
            inner = children(item)
            if item.get("kind") == "CallExpr" and inner and is_function_ref(peel(inner[0])) is not None:
                inner = inner[1:]   # the callee of a nested call is called, not handed over
            stack.extend(inner)

    def note(self, node, kind, types):
        """A function pointer may change type here (or cannot be told): `types` are the function types involved,
        or None when unknown."""
        site = self.site(node)
        key = (site["file"], site["line"], kind, None if types is None else tuple(types))
        self.conversions[key] = {"file": site["file"], "line": site["line"], "kind": kind,
                                 "types": None if types is None else list(types)}

    def retyped(self, node, kind, src, dst):
        """Record a change from type text `src` to `dst` if a function type is involved and they differ."""
        types = self.resolver.types
        a, b = types.tokens(src), types.tokens(dst)
        if a is not None and a == b:
            return
        held = [types.function_types(src, False), types.function_types(dst, False)]
        if a is None or b is None or None in held:
            return self.note(node, kind, None)
        if held[0] or held[1]:
            self.note(node, kind, sorted(set(held[0] + held[1])))

    def pointer_cast(self, node, source):
        """An explicit cast that changes what a pointer points to, or turns it into an integer or back
        (structure_casts): a fact with the class, the gate decides where it is allowed."""
        what = classify_cast(self.resolver.types, node.get("castKind"), spelled(source), spelled(node))
        if what is not None:
            site = self.site(node)
            key = (site["file"], site["line"], what, spelled(source), spelled(node))
            self.pointer_casts[key] = {"file": site["file"], "line": site["line"], "kind": what,
                                       "from": spelled(source), "to": spelled(node)}

    def int_cast(self, node, source):
        """An explicit cast that can lose a value (structure_intcasts): a fact with the class. A cast the compiler read
        from the gate's own tree (the checked conversions, `rt/conv.h`) is the gate's, not the product's: no fact."""
        place = node.get("_begin")
        if place is not None and place.expansion is not None and self.files.is_gate(place.expansion[0]):
            return
        what = classify_int_cast(self.resolver.types, node, source)
        if what is not None:
            site = self.site(node)
            key = (site["file"], site["line"], what, spelled(source), spelled(node))
            self.int_casts[key] = {"file": site["file"], "line": site["line"], "kind": what,
                                   "from": spelled(source), "to": spelled(node)}

    def tag_unions(self, node):
        """A union defined inside this struct and declared as the member right after an enum member is tagged
        (structure_unions); remember the union nodes by identity, the walk reaches them after their struct."""
        previous, pending = None, None
        for child in children(node):
            kind = child.get("kind")
            if kind == "RecordDecl" and child.get("tagUsed") == "union" and child.get("completeDefinition"):
                pending = child
            elif kind == "FieldDecl":
                if pending is not None and spelled(child).startswith("union"):
                    if previous is not None and spelled(previous).startswith("enum "):
                        self.tagged.add(id(pending))
                pending, previous = None, child

    def declared_union(self, node):
        """Every union definition is a fact with whether it is a tagged member (structure_unions)."""
        site = self.site(node)
        tagged = id(node) in self.tagged
        self.unions[(site["file"], site["line"], tagged)] = {"file": site["file"], "line": site["line"],
                                                             "tagged": tagged}

    def convert(self, node):
        kind = node.get("kind")
        inner = children(node)
        if kind == "RecordDecl" and node.get("completeDefinition"):
            if node.get("tagUsed") == "union":
                self.declared_union(node)
            elif node.get("tagUsed") == "struct":
                self.tag_unions(node)
        if kind == "CStyleCastExpr" and inner and node.get("castKind") in CAST_KINDS \
                and not is_null_constant(inner[0]):
            self.pointer_cast(node, inner[0])
        if kind == "CStyleCastExpr" and inner and node.get("castKind") in INT_CAST_NODES:
            self.int_cast(node, inner[0])
        if kind in ("ImplicitCastExpr", "CStyleCastExpr") and inner and node.get("castKind") not in SAFE_CASTS \
                and not is_null_constant(inner[0]):
            self.retyped(node, "cast", spelled(inner[0]), spelled(node))
        elif kind == "VAArgExpr":
            self.retyped(node, "vararg", "int", spelled(node))
        elif kind == "RecordDecl" and node.get("tagUsed") == "union" and node.get("completeDefinition"):
            self.union(node)
        elif kind == "CallExpr" and len(inner) >= 3:
            callee = peel(inner[0])
            ref = is_function_ref(callee) if isinstance(callee, dict) else None
            if ref is not None and ref.get("name") in COPIERS:
                self.copy(node, inner[1], inner[2])

    def union(self, node):
        """Reading a union member of another type reinterprets it: a union with a function pointer in it and a
        member of another type is a conversion."""
        types = self.resolver.types
        fields = types.members(node)
        held = [types.item_types(f) for f in fields]
        if None in held:
            return self.note(node, "union", None)
        flat = sorted({t for h in held for t in h})
        shapes = {tuple(types.tokens(f) or ("?",)) if isinstance(f, str) else ("aggregate", i)
                  for i, f in enumerate(fields)}
        if flat and len(shapes) > 1:
            self.note(node, "union", flat)

    def copy(self, node, dst, src):
        """memcpy and friends between objects of two types, one of which holds a function pointer, copy the
        pointer unseen."""
        types = self.resolver.types
        texts = []
        for arg in (dst, src):
            while isinstance(arg, dict) and arg.get("kind") in PEEL_CAST and len(children(arg)) == 1:
                arg = children(arg)[0]
            text = spelled(arg).strip()
            texts.append(text[:-1] if text.endswith("*") else re.sub(r"\s*\[[^\]]*\]$", "", text))
        self.retyped(node, "copy", texts[0], texts[1])

    def reference(self, node):
        ref = is_function_ref(node)
        if ref is None or id(node) in self.callee_nodes:
            return
        site = self.site(node)
        self.refs.append({"to": self.resolver.key_of(ref), "file": site["file"], "line": site["line"],
                          "type": self.resolver.types.function(spelled(ref), False)})

    def cleanup(self, node):
        target = node.get("cleanup_function")
        if isinstance(target, dict) and target.get("kind") == "FunctionDecl":
            line = node["_begin"].expansion[1] if node.get("_begin") and node["_begin"].expansion else 0
            self.calls.setdefault((self.resolver.key_of(target), False),
                                  {"to": self.resolver.key_of(target), "fp_args": False, "line": line})

    def bodies(self, node):
        """The statement children of a control statement that are its body, not its condition."""
        kind = node["kind"]
        inner = node.get("inner", [])
        if kind == "IfStmt":
            return [c for c in inner[1:] if isinstance(c, dict) and c]
        if kind == "DoStmt":
            return [c for c in inner[:1] if isinstance(c, dict) and c]
        if kind == "ForStmt":
            return [c for c in inner[4:] if isinstance(c, dict) and c]
        return [c for c in inner[1:] if isinstance(c, dict) and c]

    def walk(self, node, depth, transparent, parent, index):
        if not isinstance(node, dict) or not node:
            return
        kind = node.get("kind", "")
        inner = node.get("inner", [])
        place = node.get("_begin")
        self.convert(node)
        if place is not None and place.expansion and place.expansion[0] != self.home:
            self.foreign = True   # text of another file (an `#include` inside the body)
        if kind == "CompoundStmt":
            here = depth if transparent else depth + 1
            self.nesting = max(self.nesting, here)
            self.statements += sum(1 for c in inner if isinstance(c, dict) and c)
            for child in inner:
                self.walk(child, here, False, node, 0)
            return
        if kind in DECISIONS:
            self.cyclomatic += 1
        elif kind == "BinaryOperator" and node.get("opcode") in ("&&", "||"):
            self.cyclomatic += 1
        elif kind == "CallExpr":
            self.call(node)
        elif kind == "DeclRefExpr":
            self.reference(node)
        elif kind == "CleanupAttr":
            self.cleanup(node)
        here = depth
        if kind in CONTROL:
            else_if = (kind == "IfStmt" and parent is not None and parent.get("kind") == "IfStmt"
                       and parent.get("hasElse") and parent.get("inner", [None])[-1] is node)
            here = depth if else_if else depth + 1
            self.nesting = max(self.nesting, here)
            bodies = self.bodies(node)
            self.statements += sum(1 for b in bodies if b.get("kind") != "CompoundStmt")
            for child in inner:
                transparent_child = isinstance(child, dict) and child.get("kind") == "CompoundStmt"
                self.walk(child, here, transparent_child, node, 0)
            return
        if kind in ("LabelStmt", "CaseStmt", "DefaultStmt", "AttributedStmt"):
            subs = [c for c in inner if isinstance(c, dict) and c and not c.get("kind", "").endswith("Expr")
                    and c.get("kind") != "CompoundStmt"]
            self.statements += len(subs)
        for child in inner:
            self.walk(child, here, False, node, 0)


def extent(node, files):
    """(body_lines or None, macro) from the `{` and `}` of a body."""
    begin, end = node.get("_begin"), node.get("_end")
    if begin is None or end is None:
        raise ScanError("a function body without a plain or macro location")
    macro = begin.macro or end.macro
    sizes = []
    for part in ("spelling", "expansion"):
        a, b = getattr(begin, part), getattr(end, part)
        if a is None or b is None or a[1] is None or b[1] is None or a[0] != b[0]:
            continue
        if b[1] >= a[1]:
            sizes.append(b[1] - a[1] + 1)
    return (max(sizes) if sizes else None), macro


def scan_function(func, resolver, files):
    body = body_of(func)
    place = func.get("_loc")
    if place is None or place.expansion is None or place.expansion[1] is None:
        raise ScanError("function %s has no readable location" % func.get("name"))
    file, line, _ = place.expansion
    measured = Measure(resolver, files).run(func)
    lines, macro = extent(body, files)
    if measured.foreign:
        lines = None
    end = body.get("_end")
    end_line = (end.expansion or end.spelling)[1] if end is not None else None
    params = sum(1 for c in children(func) if c.get("kind") == "ParmVarDecl")
    if "..." in func.get("type", {}).get("qualType", ""):
        params += 1
    return {
        "name": func.get("name", ""),
        "key": resolver.key_of(func),
        "static": any(m.get("storageClass") == "static" for m in resolver.groups.get(resolver.find(func["id"]), [func])),
        "file": files.show(file),
        "line": line,
        "end_line": end_line,
        "body_lines": lines,
        "split": lines is None,
        "macro": macro,
        "params": params,
        "nesting": measured.nesting,
        "cyclomatic": measured.cyclomatic,
        "statements": measured.statements,
        "calls": sorted(measured.calls.values(), key=lambda c: (c["to"], c["fp_args"])),
        "indirect": measured.indirect,
        "refs": measured.refs,
        "type": resolver.types.function(spelled(func), False),
        "conversions": sorted(measured.conversions.values(), key=conv_order),
        "pointer_casts": cast_list(measured),
        "int_casts": int_cast_list(measured),
        "unions": union_list(measured),
        "side_effects": side_effects(body, measured.site),
        "plain_chars": char_uses(body, measured.site),
    }


def cast_list(measure):
    return sorted(measure.pointer_casts.values(), key=lambda c: (c["file"], c["line"], c["kind"], c["from"], c["to"]))


def int_cast_list(measure):
    return sorted(measure.int_casts.values(), key=lambda c: (c["file"], c["line"], c["kind"], c["from"], c["to"]))


def union_list(measure):
    return sorted(measure.unions.values(), key=lambda u: (u["file"], u["line"], u["tagged"]))


def conv_order(entry):
    return (entry["file"], entry["line"], entry["kind"], json.dumps(entry["types"]))


def top_level_refs(nodes, resolver, files):
    """References to functions outside every function body (initialisers of tables and the like)."""
    measure = Measure(resolver, files)
    found = []
    stack = list(nodes)
    while stack:
        node = stack.pop()
        if not isinstance(node, dict) or not node:
            continue
        if node.get("kind") == "CallExpr":
            inner = children(node)
            callee = peel(inner[0]) if inner else None
            if isinstance(callee, dict) and is_function_ref(callee):
                measure.callee_nodes.add(id(callee))
        if node.get("kind") == "DeclRefExpr":
            ref = is_function_ref(node)
            place = node.get("_begin")
            if ref is not None and id(node) not in measure.callee_nodes and place is not None:
                file, line, _ = place.expansion
                found.append({"to": resolver.key_of(ref), "file": files.show(file), "line": line,
                              "type": resolver.types.function(spelled(ref), False)})
        stack.extend(reversed(children(node)))
    return found


def top_level_conversions(nodes, resolver, files):
    """Function-pointer conversions outside every function body (initialisers, unions, casts in tables)."""
    measure = Measure(resolver, files)
    stack = list(nodes)
    while stack:
        node = stack.pop()
        if isinstance(node, dict) and node:
            measure.convert(node)
            stack.extend(children(node))
    return (sorted(measure.conversions.values(), key=conv_order), cast_list(measure), union_list(measure),
            int_cast_list(measure))


# Declared names (T044; docs/structure.md `reserved-identifier`, `identifier-collision`): every named declaration the
# product's own text makes, with where it is, what it names (function, object, type, tag, enumerator, member, parameter),
# its scope (file, block, member), its linkage (external, internal, none) and whether it defines the name (a function
# with a body, an object that is not a bare `extern` declaration). The facts carry no verdict.
NAME_KINDS = {"FunctionDecl": "function", "VarDecl": "object", "ParmVarDecl": "object", "TypedefDecl": "type",
              "RecordDecl": "tag", "EnumDecl": "tag", "EnumConstantDecl": "enumerator", "FieldDecl": "member"}


def name_scope(parent, child, scope):
    """Scope of a child declaration of `parent`, which itself sits in `scope`."""
    kind = parent.get("kind")
    if kind == "TranslationUnitDecl":
        return "file"
    if kind == "RecordDecl":
        return "member" if child.get("kind") == "FieldDecl" else scope
    return scope if kind == "EnumDecl" else "block"


def name_linkage(node, scope):
    if node.get("kind") not in ("FunctionDecl", "VarDecl"):
        return "none"
    if scope == "file":
        return "internal" if node.get("storageClass") == "static" else "external"
    return "external" if node.get("kind") == "VarDecl" and node.get("storageClass") == "extern" else "none"


def name_defined(node):
    kind = node.get("kind")
    if kind == "FunctionDecl":
        return body_of(node) is not None
    if kind == "VarDecl":
        return node.get("storageClass") != "extern" or "init" in node
    return True


def declared_names(ast, files):
    """-> sorted list of {"file", "line", "name", "kind", "scope", "linkage", "defined"} for the named declarations outside the
    toolchain's headers and gate-owned libraries; implicit ones and ones without a place are not the product's."""
    found = {}
    stack = [(ast, "file")]
    while stack:
        node, scope = stack.pop()
        for child in children(node):
            here = name_scope(node, child, scope)
            stack.append((child, here))
            kind, place = NAME_KINDS.get(child.get("kind")), child.get("_loc")
            if kind is None or not child.get("name") or child.get("isImplicit") or place is None:
                continue
            if place.expansion is None or place.expansion[1] is None or files.is_system(place.expansion[0]):
                continue
            entry = {"file": files.show(place.expansion[0]), "line": place.expansion[1], "name": child["name"],
                     "kind": kind, "scope": here, "linkage": name_linkage(child, here),
                     "defined": name_defined(child)}
            found[tuple(sorted(entry.items()))] = entry
    return sorted(found.values(), key=lambda e: (e["file"], e["line"], e["name"], e["kind"]))


# Declared integer types (T047; docs/structure.md `plain-integer-type`): the type as the product spelled it (clang's
# `qualType`, typedefs not resolved) of every struct or union member, file-scope object, parameter and return type of an
# external function, and typedef the product's own text declares. Gate-owned headers are not the product's.
def type_text(node):
    kind = node.get("type")
    return kind.get("qualType") if isinstance(kind, dict) and isinstance(kind.get("qualType"), str) else None


def return_text(text):
    """The return type of a function type `RET (PARAMS)`; None when it returns a pointer to function or array."""
    before, _, after = text.partition("(")
    head = before.strip()
    return None if after.lstrip().startswith("*") or not head else head


def product_place(child, files):
    place = child.get("_loc")
    if place is None or place.expansion is None or place.expansion[1] is None:
        return None
    if files.is_system(place.expansion[0]) or files.is_gate(place.expansion[0]):
        return None
    return files.show(place.expansion[0]), place.expansion[1]


def type_entries(child, scope):
    """The (name, where, type) triples one declaration contributes."""
    kind, text = child.get("kind"), type_text(child)
    if text is None:
        return []
    if kind == "FieldDecl":
        return [(child.get("name") or "", "member", text)]
    if kind == "TypedefDecl":
        return [(child.get("name") or "", "typedef", text)]
    if kind == "VarDecl" and scope == "file":
        return [(child["name"], "object", text)]
    if kind == "FunctionDecl" and scope == "file" and name_linkage(child, scope) == "external":
        name = child.get("name") or ""
        entries = [(name, "return", return_text(text))] if return_text(text) else []
        params = [c for c in children(child) if c.get("kind") == "ParmVarDecl" and type_text(c)]
        return entries + [("%s#param%d" % (name, i + 1), "param", type_text(c)) for i, c in enumerate(params)]
    return []


def declared_types(ast, files):
    """-> sorted list of {"file", "line", "name", "where", "type"}; ParmVarDecl children are read with their function."""
    found = {}
    stack = [(ast, "file")]
    while stack:
        node, scope = stack.pop()
        for child in children(node):
            here = name_scope(node, child, scope)
            stack.append((child, here))
            if child.get("isImplicit") or child.get("kind") == "ParmVarDecl":
                continue
            place = product_place(child, files)
            if place is None or not (child.get("name") or child.get("kind") == "FieldDecl"):
                continue
            for name, where, text in type_entries(child, here):
                entry = {"file": place[0], "line": place[1], "name": name, "where": where, "type": text}
                found[tuple(sorted(entry.items()))] = entry
    return sorted(found.values(), key=lambda e: (e["file"], e["line"], e["name"], e["where"]))


def gate_headers(names, files):
    """Sorted include names (`rt/platform.h`) of the files the unit read from the gate's own header trees."""
    return sorted({files.show(n) for n in names if not n.startswith("<") and files.is_gate(n)})


def analyse(ast, main_file, files):
    """-> (functions, top-level refs, top-level (conversions, pointer casts, unions), names of all files the dump located something in)."""
    annotator = Annotator(files)
    annotator.visit(ast)
    resolver = Resolver(ast, files)
    functions, rest, mine = [], [], []
    for top in children(ast):
        body = body_of(top) if top.get("kind") == "FunctionDecl" else None
        place = top.get("_loc")
        if top.get("isImplicit") or (place is not None and place.expansion
                                     and files.is_system(place.expansion[0])):
            if body is None:
                rest.append(top)
            continue
        if body is not None:
            functions.append(scan_function(top, resolver, files))
        else:
            rest.append(top)
            mine.append(top)
    # every definition the tree holds must have been accounted for (a nested or odd one is a scan failure)
    placed = sum(1 for m in (n for g in resolver.groups.values() for n in g)
                 if body_of(m) is not None and not m.get("isImplicit")
                 and not (m.get("_loc") and m["_loc"].expansion and files.is_system(m["_loc"].expansion[0])))
    if placed != len(functions):
        raise ScanError("the tree holds %d function definitions, the scan accounted for %d"
                        % (placed, len(functions)))
    refs = top_level_refs(rest, resolver, files)
    return functions, refs, top_level_conversions(mine, resolver, files), annotator.main_seen


def file_facts(names, files):
    facts = {}
    for name in names:
        source = files.get(name)
        if source is None or files.is_system(name):
            continue
        facts[files.show(name)] = {"path": files.show(name), "lines": source.lines,
                                     "bytes": source.size, "longest_line": source.longest}
    return [facts[k] for k in sorted(facts)]


def parse_include_list(text, files):
    names = []
    for line in text.splitlines():
        match = _INCLUDE_LINE.match(line)
        if match and not files.is_system(match.group(2)):
            names.append(os.path.normpath(match.group(2)))
    return names


_WRAPPER_LINE = re.compile(r'#[ \t]*include[ \t]*"([^"\n]+)"')


def strip_comments(text, cscan=None):
    """The logical lines of the text, one per line, as the one lexer reads them (`cscan.logical_lines`, #330: trigraphs,
    splices, a comment as one space). A comment that never ends is an error."""
    cscan = load_cscan() if cscan is None else cscan
    try:
        return "\n".join(line for _, line in cscan.logical_lines(text))
    except cscan.LexError as error:
        raise ScanError("unterminated comment (%s)" % error) from error


def check_wrapper(src, include_text, seen, files):
    """A main file the dump never names is accepted only as a wrapper: nothing but `#include "x"` lines, and the
    dump has a location in every file they name. Anything else would be a scan that saw nothing of the source."""
    blind = "no location of the dump names %s; the scan would be blind" % src
    with open(src, "rb") as handle:
        text = handle.read().decode("utf-8", "replace")
    try:
        lines = [ln.strip() for ln in strip_comments(text, files.cscan).splitlines() if ln.strip()]
    except ScanError as exc:
        raise ScanError("%s (%s)" % (blind, exc)) from exc
    wanted = []
    for line in lines:
        match = _WRAPPER_LINE.fullmatch(line)
        if match is None:
            raise ScanError("%s (it is not only `#include \"...\"` lines)" % blind)
        wanted.append(os.path.normpath(match.group(1)))
    if not wanted:
        raise ScanError("%s (it is empty)" % blind)
    located = {os.path.normpath(n) for n in seen}
    read = parse_include_list(include_text, files)
    for name in wanted:
        hits = [r for r in read if r == name or r.endswith("/" + name)]
        if not any(h in located for h in hits):
            raise ScanError("%s (the included %s produced no location)" % (blind, name))


def refuse_source(name, data, files):
    """The rules over the real text of a product file (`cscan.source_refusals`: #324's GNU line marker, which could say
    "entering" a gate path for the product's own text, and any later rule of `cscan.SOURCE_RULES`): the first refusal fails
    the unit, whatever warning flags its compile had."""
    cscan = files.cscan
    try:
        found = cscan.source_refusals(data.decode("utf-8", "replace"))
    except cscan.LexError as error:
        raise ScanError("%s: %s" % (files.show(name), error)) from error
    if found:
        line, rule, why = found[0]
        raise ScanError("%s:%d: %s; the scan refuses it (%s)" % (files.show(name), line, why, rule))


def check_read(names, files):
    """#324: every file the compiler read outside the toolchain."""
    for name in sorted(names):
        source = files.get(name)
        if source is not None and not files.is_system(name):
            refuse_source(name, source.data, files)


def check_declared(paths, files):
    """#331: every source and header the module declares, whatever the release compile opens. A header that only another
    build mode includes (`#if __has_feature(memory_sanitizer)`) is read by no compile the scanner runs, and the fact
    scanner reads that mode's `clang -E` text."""
    for path in sorted(set(paths)):
        with open(path, "rb") as handle:
            refuse_source(path, handle.read(), files)


def unit_facts(label, src, ast, include_text, files):
    main = os.path.normpath(src)
    read = {main}
    read.update(parse_include_list(include_text, files))
    check_read(read, files)   # before anything of the dump is believed
    functions, refs, (conversions, casts, unions, int_casts), seen = analyse(ast, main, files)
    if not any(os.path.normpath(n) == main for n in seen):
        check_wrapper(src, include_text, seen, files)
    names = set(read)
    names.update(os.path.normpath(n) for n in seen if not n.startswith("<") and not files.is_system(n))
    check_read(names - read, files)
    return {"src": files.show(src), "files": file_facts(sorted(names), files),
            "functions": sorted(functions, key=lambda f: (f["file"], f["line"], f["key"])),
            "refs": sorted(refs, key=lambda r: (r["file"], r["line"], r["to"])),
            "conversions": conversions, "pointer_casts": casts, "int_casts": int_casts, "unions": unions,
            "names": declared_names(ast, files), "declared_types": declared_types(ast, files),
            "gate_files": gate_headers(names, files)}


def canonical(obj):
    return (json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=True) + "\n").encode("ascii")


def cmd_unit(args, command):
    cscan = load_cscan(args.cscan)
    files = Files(args.system_root, args.vendor_marker, args.gate_marker, cscan.OutputRoot.of_output(args.out), cscan,
                  product_cell=args.product_cell, product_root=args.product_root)
    if command:
        done = subprocess.run(command + ["-Xclang", "-ast-dump=json", "-fsyntax-only", "-H", args.src],
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if done.returncode != 0:
            sys.stderr.write(done.stderr.decode("utf-8", "replace"))
            raise ScanError("clang failed with status %d" % done.returncode)
        ast = json.loads(done.stdout)
        include_text = done.stderr.decode("utf-8", "replace")
    else:
        with open(args.ast, "rb") as handle:
            ast = json.loads(handle.read())
        with open(args.include_list, "r", encoding="utf-8") as handle:
            include_text = handle.read()
    unit = unit_facts(args.label, args.src, ast, include_text, files)
    with open(args.out, "wb") as handle:
        handle.write(canonical(unit))


def cmd_combine(args):
    units = []
    for path in args.units:
        with open(path, "rb") as handle:
            units.append(json.loads(handle.read()))
    cscan = load_cscan(args.cscan)
    files = Files([], (), (), cscan.OutputRoot.of_output(args.out), cscan, product_cell=args.product_cell,
                  product_root=args.product_root)
    wanted = sorted(files.show(s) for s in args.src)
    got = sorted(u["src"] for u in units)
    if got != wanted:
        raise ScanError("units %r do not match the sources %r" % (got, wanted))
    check_declared(args.declared, files)
    document = {"schema": SCHEMA, "label": cscan.bind_label(args.label, args.gate_cell, args.product_cell),
                "kind": args.kind,
                "deps": sorted(cscan.bind_label(dep, args.gate_cell, args.product_cell) for dep in args.dep),
                "srcs": wanted, "units": sorted(units, key=lambda u: u["src"])}
    with open(args.out, "wb") as handle:
        handle.write(canonical(document))


def main(argv):
    command = []
    if "--" in argv:
        split = argv.index("--")
        argv, command = argv[:split], argv[split + 1:]
    parser = argparse.ArgumentParser(allow_abbrev=False)
    sub = parser.add_subparsers(dest="mode", required=True)
    unit = sub.add_parser("unit")
    unit.add_argument("--label", required=True)
    unit.add_argument("--src", required=True)
    unit.add_argument("--out", required=True)
    unit.add_argument("--system-root", action="append", default=[])
    unit.add_argument("--vendor-marker", action="append", default=[])
    unit.add_argument("--gate-marker", action="append", default=[])
    unit.add_argument("--ast")
    unit.add_argument("--include-list")
    unit.add_argument("--cscan", required=True, help="path of cscan.py (the output-layout walk)")
    unit.add_argument("--product-cell", required=True, help="the cell of the module (#361, rules/structure.bzl)")
    unit.add_argument("--product-root", required=True,
                      help="the directory of that cell, as Buck2 renders its cell root for the action (#402)")
    comb = sub.add_parser("combine")
    comb.add_argument("--cscan", required=True, help="path of cscan.py (the label binding)")
    comb.add_argument("--gate-cell", required=True, help="the cell of the gate's own targets (rules/structure.bzl)")
    comb.add_argument("--product-cell", required=True,
                      help="the cell of the module, whose labels are written without a cell (#361, rules/structure.bzl)")
    comb.add_argument("--product-root", required=True,
                      help="the directory of that cell, as Buck2 renders its cell root for the action (#402)")
    comb.add_argument("--label", required=True)
    comb.add_argument("--kind", required=True)
    comb.add_argument("--dep", action="append", default=[])
    comb.add_argument("--src", action="append", default=[])
    comb.add_argument("--declared", action="append", default=[],
                      help="a source or header file the module declares (#331: its text is checked, whatever mode reads it)")
    comb.add_argument("--out", required=True)
    comb.add_argument("units", nargs="+")
    args = parser.parse_args(argv)
    try:
        if args.mode == "unit":
            if bool(command) == bool(args.ast):
                raise ScanError("give either a clang command after -- or --ast with --include-list")
            cmd_unit(args, command)
        else:
            cmd_combine(args)
    except (ScanError, ValueError, KeyError, OSError) as exc:
        sys.stderr.write("structure_scan: %s: %s\n" % (type(exc).__name__, exc))
        return 1
    return 0


def run_big_stack(argv):
    """The dump nests as deep as the code does; walk it on a thread with room for that."""
    sys.setrecursionlimit(200000)
    threading.stack_size(1024 * 1024 * 1024)
    result = []
    thread = threading.Thread(target=lambda: result.append(main(argv)))
    thread.start()
    thread.join()
    return result[0] if result else 1


if __name__ == "__main__":
    sys.exit(run_big_stack(sys.argv[1:]))
