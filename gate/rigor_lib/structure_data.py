"""Reading the files `c_structure` produces (rules/structure.bzl, structure_scan.py).

They come out of a build action but are still input: the reader accepts exactly the documented shape and
nothing else (exit 2 otherwise), so a malformed or padded file cannot pass. Facts only; `structure` decides.
"""

import os
from dataclasses import dataclass

from rigor_lib import jsonio
from rigor_lib.errors import InternalError
from rigor_lib.facts_data import LABEL

SCHEMA = 1
KINDS = ("c_library", "c_binary", "c_test", "c_fuzz", "c_sim", "c_android_so")
EXEMPT_KINDS = ("c_test", "c_fuzz")   # present, but not graded
FUNCTION_KEYS = ("name", "key", "static", "file", "line", "end_line", "body_lines", "split", "macro",
                 "params", "nesting", "cyclomatic", "statements", "calls", "indirect", "refs")
# Type facts (T063). Optional so that facts made before them still read; their absence means "untyped": the
# decision then falls back to the rule that needs no types (structure.py).
FUNCTION_TYPE_KEYS = ("type", "conversions", "pointer_casts", "int_casts", "unions", "side_effects", "plain_chars")
VENDOR_CALL_KEYS = ("lib", "passes", "opaque")
CONVERSION_KINDS = ("cast", "union", "copy", "vararg")
SIDE_EFFECT_KINDS = ("multiple", "condition")
CHAR_CONTEXTS = ("arithmetic", "comparison", "shift", "index", "conversion")
NAME_KINDS = ("function", "object", "type", "tag", "enumerator", "member")
TYPE_WHERES = ("member", "object", "param", "return", "typedef")
NAME_SCOPES = ("file", "block", "member")
NAME_LINKAGES = ("external", "internal", "none")
INT_CAST_KINDS = ("narrowing", "float-to-int", "to-enum", "to-bool", "unknown-int")
POINTER_CAST_KINDS = ("byte-to-object", "unrelated-object", "function-pointer", "pointer-to-integer",
                      "integer-to-pointer", "unknown-pointer")


@dataclass(frozen=True)
class Func:
    name: str
    key: str
    file: str
    line: int
    end_line: int
    body_lines: object   # int, or None when the body is split over files
    split: bool
    macro: bool
    params: int
    nesting: int
    cyclomatic: int
    statements: int
    calls: tuple         # of (to, fp_args)
    indirect: tuple      # of (file, line, canonical type of the pointee function, or None)
    refs: tuple          # of (to, file, line, type of the referenced declaration or None): the address is taken
    type: object = None  # canonical function type of the definition, or None (unknown or absent)
    conversions: object = None   # tuple of Conversion, or None when the facts carry none
    pointer_casts: tuple = ()    # of PointerCast made in the body (T040); absent in older facts = none recorded
    int_casts: tuple = ()        # of IntCast made in the body (T069); absent in older facts = none recorded
    unions: tuple = ()           # of UnionDecl defined in the body (T041); absent in older facts = none recorded
    side_effects: tuple = ()     # of SideEffect: full expressions of the body that break the rule (T043)
    plain_chars: tuple = ()      # of PlainChar: uses of plain char that depend on its signedness (T048)
    vendor: tuple = ()   # of (to, lib, passes, opaque, line): the calls into gate-owned vendored libraries (T106)


@dataclass(frozen=True)
class Conversion:
    """A place where a function pointer may change type. `types` are the canonical function types involved;
    None = the scanner could not tell."""
    file: str
    line: int
    kind: str
    types: object


@dataclass(frozen=True)
class PointerCast:
    """An explicit cast of a pointer the language subset forbids outside the cast module (structure_scan)."""
    file: str
    line: int
    kind: str
    src: str
    dst: str


@dataclass(frozen=True)
class IntCast:
    """An explicit cast that can lose a value: narrower integer, float to integer, integer to enum or bool."""
    file: str
    line: int
    kind: str
    src: str
    dst: str


@dataclass(frozen=True)
class UnionDecl:
    """A union definition; `tagged`: a member of a struct, right after an enum member (structure_unions)."""
    file: str
    line: int
    tagged: bool


@dataclass(frozen=True)
class SideEffect:
    """A full expression with several side-effect operators (`multiple`) or one in a condition, an argument or an
    operand of `&&`, `||`, `?:` (`condition`); see structure_effects."""
    file: str
    line: int
    kind: str


@dataclass(frozen=True)
class NameDecl:
    """A named declaration of the product's text (T044; structure_names): what it names, its scope and linkage."""
    file: str
    line: int
    name: str
    kind: str
    scope: str
    linkage: str
    defined: bool


@dataclass(frozen=True)
class TypeDecl:
    """A declared type of the product's text, as spelled (T047; structure_ints): where it stands and its name."""
    file: str
    line: int
    name: str
    where: str
    type: str


@dataclass(frozen=True)
class PlainChar:
    """A use of a plain `char` as an operand of arithmetic, comparison, shift or index, or widened (structure_chars)."""
    file: str
    line: int
    context: str


@dataclass(frozen=True)
class FileFact:
    path: str
    lines: int
    bytes: int
    longest_line: int


@dataclass(frozen=True)
class Unit:
    src: str
    files: tuple
    functions: tuple
    refs: tuple
    conversions: object = None   # tuple of Conversion made outside every function, or None when absent
    pointer_casts: tuple = ()    # of PointerCast made outside every function
    unions: tuple = ()           # of UnionDecl defined outside every function
    names: tuple = ()            # of NameDecl made anywhere in the unit (T044); absent in older facts = none recorded
    declared_types: tuple = ()   # of TypeDecl (T047); absent in older facts = none recorded
    gate_files: tuple = ()       # include names the compiler read from the gate's own header trees (T047); absent = none
    int_casts: tuple = ()        # of IntCast made outside every function


@dataclass(frozen=True)
class Structure:
    label: str
    kind: str
    deps: tuple
    srcs: tuple
    units: tuple


def _fail(path, why):
    raise InternalError("%s: %s" % (path, why))


def _exact(path, obj, keys, what):
    if not isinstance(obj, dict) or set(obj) != set(keys):
        _fail(path, "%s must be an object with exactly the keys %s" % (what, sorted(keys)))
    return obj


def _int(path, value, what):
    if type(value) is not int or value < 0:
        _fail(path, "%s must be a non-negative integer" % what)
    return value


def _text(path, value, what):
    if not isinstance(value, str) or not value:
        _fail(path, "%s must be a non-empty string" % what)
    return value


def _str(path, value, what):
    if not isinstance(value, str):
        _fail(path, "%s must be a string" % what)
    return value


def _bool(path, value, what):
    if type(value) is not bool:
        _fail(path, "%s must be a boolean" % what)
    return value


def _list(path, value, what):
    if not isinstance(value, list):
        _fail(path, "%s must be a list" % what)
    return value


def _optional(path, obj, required, optional, what):
    if not isinstance(obj, dict) or not set(required) <= set(obj) <= set(required) | set(optional):
        _fail(path, "%s must be an object with the keys %s and maybe %s" % (what, sorted(required), sorted(optional)))
    return obj


def _type(path, value, what):
    """A canonical function type, or null for unknown (a key that is absent is unknown as well)."""
    if value is not None and (not isinstance(value, str) or "(" not in value or not value.endswith(")")):
        _fail(path, "%s must be a canonical function type `RET ( PARAMS )` or null" % what)
    return value


def _sites(path, entries, what):
    found = []
    for entry in _list(path, entries, what):
        _optional(path, entry, ("file", "line"), ("type",), what)
        found.append((_text(path, entry["file"], what), _int(path, entry["line"], what),
                      _type(path, entry.get("type"), what + " type")))
    return tuple(found)


def _refs(path, entries, what):
    found = []
    for entry in _list(path, entries, what):
        _optional(path, entry, ("to", "file", "line"), ("type",), what)
        found.append((_text(path, entry["to"], what), _text(path, entry["file"], what),
                      _int(path, entry["line"], what), _type(path, entry.get("type"), what + " type")))
    return tuple(found)


def _conversions(path, entries):
    if entries is None:
        return None
    found = []
    for entry in _list(path, entries, "conversions"):
        _exact(path, entry, ("file", "line", "kind", "types"), "conversion")
        if entry["kind"] not in CONVERSION_KINDS:
            _fail(path, "bad conversion kind %r" % (entry["kind"],))
        types = entry["types"]
        if types is not None:
            types = tuple(_type(path, t, "conversion type") or _fail(path, "a conversion type is null")
                          for t in _list(path, types, "conversion types"))
        found.append(Conversion(_text(path, entry["file"], "conversion file"), _int(path, entry["line"], "line"),
                                entry["kind"], types))
    return tuple(found)


def _pointer_casts(path, entries):
    if entries is None:
        return ()
    found = []
    for entry in _list(path, entries, "pointer_casts"):
        _exact(path, entry, ("file", "line", "kind", "from", "to"), "pointer cast")
        if entry["kind"] not in POINTER_CAST_KINDS:
            _fail(path, "bad pointer cast kind %r" % (entry["kind"],))
        found.append(PointerCast(_text(path, entry["file"], "pointer cast file"), _int(path, entry["line"], "line"),
                                 entry["kind"], _text(path, entry["from"], "pointer cast from"),
                                 _text(path, entry["to"], "pointer cast to")))
    return tuple(found)


def _int_casts(path, entries):
    if entries is None:
        return ()
    found = []
    for entry in _list(path, entries, "int_casts"):
        _exact(path, entry, ("file", "line", "kind", "from", "to"), "integer cast")
        if entry["kind"] not in INT_CAST_KINDS:
            _fail(path, "bad integer cast kind %r" % (entry["kind"],))
        found.append(IntCast(_text(path, entry["file"], "integer cast file"), _int(path, entry["line"], "line"),
                             entry["kind"], _text(path, entry["from"], "integer cast from"),
                             _text(path, entry["to"], "integer cast to")))
    return tuple(found)


def _unions(path, entries):
    if entries is None:
        return ()
    found = []
    for entry in _list(path, entries, "unions"):
        _exact(path, entry, ("file", "line", "tagged"), "union")
        if not isinstance(entry["tagged"], bool):
            _fail(path, "union tagged must be true or false")
        found.append(UnionDecl(_text(path, entry["file"], "union file"), _int(path, entry["line"], "line"),
                               entry["tagged"]))
    return tuple(found)


def _side_effects(path, entries):
    if entries is None:
        return ()
    found = []
    for entry in _list(path, entries, "side_effects"):
        _exact(path, entry, ("file", "line", "kind"), "side effect")
        if entry["kind"] not in SIDE_EFFECT_KINDS:
            _fail(path, "side effect kind must be one of %s" % ", ".join(SIDE_EFFECT_KINDS))
        found.append(SideEffect(_text(path, entry["file"], "side effect file"), _int(path, entry["line"], "line"),
                                entry["kind"]))
    return tuple(found)


def _names(path, entries):
    if entries is None:
        return ()
    found = []
    for entry in _list(path, entries, "names"):
        _exact(path, entry, ("file", "line", "name", "kind", "scope", "linkage", "defined"),
               "declared name")
        for key, allowed in (("kind", NAME_KINDS), ("scope", NAME_SCOPES), ("linkage", NAME_LINKAGES)):
            if entry[key] not in allowed:
                _fail(path, "declared name %s must be one of %s" % (key, ", ".join(allowed)))
        if not isinstance(entry["defined"], bool):
            _fail(path, "declared name defined must be true or false")
        found.append(NameDecl(_text(path, entry["file"], "name file"), _int(path, entry["line"], "line"),
                              _text(path, entry["name"], "name"), entry["kind"], entry["scope"], entry["linkage"],
                              entry["defined"]))
    return tuple(found)


def _declared_types(path, entries):
    if entries is None:
        return ()
    found = []
    for entry in _list(path, entries, "declared_types"):
        _exact(path, entry, ("file", "line", "name", "where", "type"), "declared type")
        if entry["where"] not in TYPE_WHERES:
            _fail(path, "declared type where must be one of %s" % ", ".join(TYPE_WHERES))
        found.append(TypeDecl(_text(path, entry["file"], "type file"), _int(path, entry["line"], "line"),
                              _str(path, entry["name"], "type name"),
                              entry["where"], _text(path, entry["type"], "type")))
    return tuple(found)


def _gate_files(path, entries):
    if entries is None:
        return ()
    return tuple(_text(path, e, "gate file") for e in _list(path, entries, "gate_files"))


def _plain_chars(path, entries):
    if entries is None:
        return ()
    found = []
    for entry in _list(path, entries, "plain_chars"):
        _exact(path, entry, ("file", "line", "context"), "plain char")
        if entry["context"] not in CHAR_CONTEXTS:
            _fail(path, "plain char context must be one of %s" % ", ".join(CHAR_CONTEXTS))
        found.append(PlainChar(_text(path, entry["file"], "plain char file"), _int(path, entry["line"], "line"),
                               entry["context"]))
    return tuple(found)


def _calls(path, entries):
    """-> (calls, vendor calls). The keys `lib`, `passes` and `opaque` (T106) come all together or not at all."""
    found, vendor = [], []
    for entry in _list(path, entries, "calls"):
        _optional(path, entry, ("to", "fp_args", "line"), VENDOR_CALL_KEYS, "call")
        target = _text(path, entry["to"], "call target")
        found.append((target, _bool(path, entry["fp_args"], "fp_args")))
        line = _int(path, entry["line"], "call line")
        extra = set(entry) & set(VENDOR_CALL_KEYS)
        if extra and extra != set(VENDOR_CALL_KEYS):
            _fail(path, "a call lists %s: lib, passes and opaque come together" % sorted(extra))
        if extra:
            passes = tuple(_text(path, p, "passed function") for p in _list(path, entry["passes"], "passes"))
            vendor.append((target, _text(path, entry["lib"], "lib"), passes, _bool(path, entry["opaque"], "opaque"), line))
    return tuple(found), tuple(vendor)


def parse_function(path, entry):
    _optional(path, entry, FUNCTION_KEYS, FUNCTION_TYPE_KEYS, "function")
    _bool(path, entry["static"], "static")
    split = _bool(path, entry["split"], "split")
    body = entry["body_lines"]
    if split != (body is None) or (not split and _int(path, body, "body_lines") < 1):
        _fail(path, "body_lines must be null exactly when the body is split")
    calls, vendor = _calls(path, entry["calls"])
    return Func(
        name=_text(path, entry["name"], "function name"), key=_text(path, entry["key"], "function key"),
        file=_text(path, entry["file"], "function file"), line=_int(path, entry["line"], "line"),
        end_line=_int(path, entry["end_line"], "end_line"), body_lines=body, split=split,
        macro=_bool(path, entry["macro"], "macro"), params=_int(path, entry["params"], "params"),
        nesting=_int(path, entry["nesting"], "nesting"), cyclomatic=_int(path, entry["cyclomatic"], "cyclomatic"),
        statements=_int(path, entry["statements"], "statements"), calls=calls,
        indirect=_sites(path, entry["indirect"], "indirect"), refs=_refs(path, entry["refs"], "refs"),
        type=_type(path, entry.get("type"), "function type"), conversions=_conversions(path, entry.get("conversions")),
        pointer_casts=_pointer_casts(path, entry.get("pointer_casts")),
        int_casts=_int_casts(path, entry.get("int_casts")),
        unions=_unions(path, entry.get("unions")), side_effects=_side_effects(path, entry.get("side_effects")),
        plain_chars=_plain_chars(path, entry.get("plain_chars")),
        vendor=vendor)


def parse_file(path, entry):
    _exact(path, entry, ("path", "lines", "bytes", "longest_line"), "file")
    return FileFact(_text(path, entry["path"], "file path"), _int(path, entry["lines"], "lines"),
                    _int(path, entry["bytes"], "bytes"), _int(path, entry["longest_line"], "longest_line"))


def parse_unit(path, unit):
    _optional(path, unit, ("src", "files", "functions", "refs"),
              ("conversions", "pointer_casts", "int_casts", "unions", "names", "declared_types", "gate_files"), "unit")
    files = tuple(parse_file(path, f) for f in _list(path, unit["files"], "files"))
    if len({f.path for f in files}) != len(files):
        _fail(path, "a file listed twice in a unit")
    src = _text(path, unit["src"], "unit src")
    if src not in {f.path for f in files}:
        _fail(path, "unit %s does not list its own source among its files" % src)
    return Unit(src, files, tuple(parse_function(path, f) for f in _list(path, unit["functions"], "functions")),
                _refs(path, unit["refs"], "refs"), _conversions(path, unit.get("conversions")),
                _pointer_casts(path, unit.get("pointer_casts")), _unions(path, unit.get("unions")),
                _names(path, unit.get("names")), _declared_types(path, unit.get("declared_types")),
                _gate_files(path, unit.get("gate_files")), _int_casts(path, unit.get("int_casts")))


def parse_structure(path, data):
    try:
        document = jsonio.strict_loads(data)
    except ValueError as exc:
        raise InternalError("%s: not valid JSON: %s" % (path, exc)) from exc
    _exact(path, document, ("schema", "label", "kind", "deps", "srcs", "units"), "structure file")
    if type(document["schema"]) is not int or document["schema"] != SCHEMA:
        _fail(path, "unsupported schema")
    label = document["label"]
    if not isinstance(label, str) or not LABEL.fullmatch(label):
        _fail(path, "bad label %r" % (label,))
    if document["kind"] not in KINDS:
        _fail(path, "bad kind %r" % (document["kind"],))
    deps = _list(path, document["deps"], "deps")
    if not all(isinstance(d, str) and LABEL.fullmatch(d) for d in deps) or len(set(deps)) != len(deps):
        _fail(path, "deps must be distinct labels")
    srcs = _list(path, document["srcs"], "srcs")
    units = tuple(parse_unit(path, u) for u in _list(path, document["units"], "units"))
    if not units or sorted(srcs) != sorted(u.src for u in units) or len(set(srcs)) != len(srcs):
        _fail(path, "srcs and units disagree (a source without a unit, or the reverse)")
    return Structure(label, document["kind"], tuple(sorted(deps)), tuple(sorted(srcs)), units)


def load_structure_dir(directory):
    """label -> Structure for every `*.json` in `directory`. Anything else, an empty directory, or two
    files for one label is exit 2."""
    if not os.path.isdir(directory):
        raise InternalError("structure facts path is not a directory: %s" % directory)
    result = {}
    for name in sorted(os.listdir(directory)):
        full = os.path.join(directory, name)
        if not name.endswith(".json") or not os.path.isfile(full) or os.path.islink(full):
            raise InternalError("%s: not a structure file (only regular *.json files belong here)" % full)
        parsed = parse_structure(full, jsonio.read_bytes(full))
        if parsed.label in result:
            raise InternalError("%s: second structure file for %s" % (full, parsed.label))
        result[parsed.label] = parsed
    if not result:
        raise InternalError("no structure facts in %s" % directory)
    return result
