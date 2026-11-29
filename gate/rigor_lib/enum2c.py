"""`enum2c`: an enum's names and values -> the enum and its switch-based decoder (T069, `c_enum`, docs/conv.md).

Runs inside a Buck2 action (`rules/enum.bzl`) and in the unit tests; Python 3.8+ stdlib only, no import of the
rest of the gate (a Buck action runs it with `python3 -I -B`).

    python3 -I -B enum2c.py --symbol S --header pkg/name.h --value NAME=N... --out-h FILE --out-c FILE

The header (include guard `C_ENUM_<S>_<hash of its include path>_H`, `guard`) defines `enum S { NAME = N, ... };` (the
order given) and declares `bool S_decode(uint32_t raw, enum S *out);`. The source defines the decoder as one `switch (raw)` with a `case` per
value that writes the enumerator and returns true, and a `default` that returns false and leaves `*out` as it was: the
only way a product turns an integer read from input into an enum value, since `(enum S)raw` is
`unchecked-narrowing-cast`. The generated code has no cast. The output is a pure function of the inputs.
Every refusal is a build error (exit 1, one line on stderr, no output file): a symbol or a name that is not a C
identifier, is reserved (C17 7.1.3: `_` first; 7.31: `E`, `is`, `to`, `str`, `mem` prefixes for the decoder's
external name) or a keyword; no value; a name or a value given twice; a value that is not a decimal integer from 0 to
2147483647 (an enumeration constant is an `int`; a wire value is not negative).
"""

import argparse
import hashlib
import re
import sys

MAX_VALUE = 2147483647
MAX_VALUES = 4096
MAX_SYMBOL = 31 - len("_decode")   # the decoder's external name stays within the 31 significant characters
SYMBOL = re.compile(r"[A-Za-z][A-Za-z0-9_]*\Z")
NAME = re.compile(r"[A-Za-z][A-Za-z0-9_]*\Z")
VALUE = re.compile(r"(0|[1-9][0-9]*)\Z")
HEADER_PATH = re.compile(r"[A-Za-z0-9_./+-]+\Z")
FUTURE = re.compile(r"(?:str|mem|is|to)[a-z]|E[0-9A-Z]")   # structure_names.FUTURE: the library's future names
C_KEYWORDS = frozenset((
    "auto break case char const continue default do double else enum extern float for goto if inline int long "
    "register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while "
    "bool true false NULL raw out").split()
    + ["_Alignas", "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic", "_Imaginary", "_Noreturn",
       "_Static_assert", "_Thread_local"])


class EnumError(Exception):
    """A build error; the text says what is wrong and with which value."""


def check_symbol(symbol):
    if not isinstance(symbol, str) or not SYMBOL.match(symbol):
        raise EnumError("symbol %r is not a C identifier ([A-Za-z][A-Za-z0-9_]*)" % (symbol,))
    if len(symbol) > MAX_SYMBOL:
        raise EnumError("symbol %r is longer than %d characters" % (symbol, MAX_SYMBOL))
    if symbol in C_KEYWORDS:
        raise EnumError("symbol %r is a C keyword or a name the decoder uses" % symbol)
    if FUTURE.match(symbol + "_decode"):
        raise EnumError("symbol %r: the decoder %s_decode is a reserved name (C17 7.31)" % (symbol, symbol))
    return symbol


def check_header_path(path):
    if not HEADER_PATH.match(path) or ".." in path.split("/") or path.startswith("/"):
        raise EnumError("%r is not a plain include path" % path)
    return path


def parse_values(items):
    """`NAME=N` strings, in order -> [(name, value)]."""
    if not items:
        raise EnumError("an enum needs at least one value")
    if len(items) > MAX_VALUES:
        raise EnumError("%d values is more than %d" % (len(items), MAX_VALUES))
    pairs, names, values = [], {}, {}
    for item in items:
        name, sep, text = item.partition("=")
        if not sep or not NAME.match(name):
            raise EnumError("%r is not NAME=VALUE with NAME a C identifier" % (item,))
        if name in C_KEYWORDS:
            raise EnumError("name %r is a C keyword or a name the decoder uses" % name)
        if not VALUE.match(text) or int(text) > MAX_VALUE:
            raise EnumError("%s: value %r is not a decimal integer from 0 to %d" % (name, text, MAX_VALUE))
        value = int(text)
        if name in names:
            raise EnumError("name %s is given twice" % name)
        if value in values:
            raise EnumError("value %d is given twice (%s and %s)" % (value, values[value], name))
        names[name], values[value] = value, name
        pairs.append((name, value))
    return pairs


def guard(symbol, header):
    """The include guard: the symbol in upper case for the reader, then the first 16 hex digits of the SHA-256 of the
    header's include path (`<package>/<name>.h`: the module's label, letter case kept). Two `c_enum` targets of one
    product have two include paths, so their guards differ even when their symbols differ only in case (`cmd`, `Cmd`)
    or are equal; the guard stays within the 63 significant characters of a macro name (C17 5.2.4.1)."""
    digest = hashlib.sha256(header.encode("ascii")).hexdigest()[:16].upper()
    return "C_ENUM_%s_%s_H" % (symbol.upper(), digest)


def render_header(symbol, pairs, header):
    lines = ["/* Generated by enum2c.py (c_enum). Do not edit. */", "#ifndef %s" % guard(symbol, header),
             "#define %s" % guard(symbol, header), "", "#include <stdbool.h>", "#include <stdint.h>", "",
             "enum %s {" % symbol]
    lines += ["    %s = %d," % (name, value) for name, value in pairs]
    lines += ["};", "",
              "/* true: `raw` is the value of an enumerator, now in *out; false: it is none, *out is unchanged. */",
              "bool %s_decode(uint32_t raw, enum %s *out);" % (symbol, symbol), "", "#endif", ""]
    return "\n".join(lines)


def render_source(symbol, header, pairs):
    lines = ["/* Generated by enum2c.py (c_enum). Do not edit. */", '#include "%s"' % header, "",
             "#include <stdbool.h>", "#include <stdint.h>", "",
             "bool %s_decode(uint32_t raw, enum %s *out) {" % (symbol, symbol), "    switch (raw) {"]
    for name, value in pairs:
        lines += ["    case %dU:" % value, "        *out = %s;" % name, "        return true;"]
    lines += ["    default:", "        return false;", "    }", "}", ""]
    return "\n".join(lines)


def write(path, text):
    with open(path, "wb") as handle:
        handle.write(text.encode("ascii"))


def build(symbol, header, items):
    """-> (header text, source text); raises EnumError."""
    check_symbol(symbol)
    check_header_path(header)
    pairs = parse_values(items)
    for name, _ in pairs:
        if name == symbol or name == symbol + "_decode":
            raise EnumError("name %s is the enum's own symbol or its decoder" % name)
    return render_header(symbol, pairs, header), render_source(symbol, header, pairs)


def parser():
    p = argparse.ArgumentParser(prog="enum2c", allow_abbrev=False)
    p.add_argument("--symbol", required=True)
    p.add_argument("--header", required=True, help="include path of the generated header")
    p.add_argument("--value", action="append", default=[], help="NAME=VALUE, in declaration order")
    p.add_argument("--out-h", required=True)
    p.add_argument("--out-c", required=True)
    return p


def main(argv):
    args = parser().parse_args(argv)
    try:
        header, source = build(args.symbol, args.header, args.value)
    except EnumError as error:
        print("enum2c: error: %s" % error, file=sys.stderr)
        return 1
    write(args.out_h, header)
    write(args.out_c, source)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
