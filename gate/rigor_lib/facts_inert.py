"""The second preprocessor run of one unit, where no product macro expands (#340). Runs inside a Buck2 action on RE
(`rules/facts.bzl`), Python 3.8+ stdlib only.

    python3 -I -B facts_inert.py --cscan cscan.py [--system-root R]... [--vendor-marker M]... [--gate-marker M]...
                                 --product-cell CELL --product-root DIR --preprocessed PRE --out FILE -- COMPILE COMMAND...

A product macro defined before a toolchain or vendored header renames what that header's text declares. #332 reads the
header's own file, which spells most of those names; a name the header builds with `##` (glibc's `__MATH_PRECNAME(sin,
f)` is `sinf`, mbedTLS's `MBEDTLS_PRIVATE(s)` is `private_s`) is in no file, only in the preprocessed text, where the
product macro has already renamed it. So the unit is preprocessed again with the very same compile command, and the
scanner compares what each toolchain or vendored file spells in both runs (`cscan.Collector.produces`).

How the product's macros are made inert: the compiler reads every toolchain or vendored header the first run entered
(`cscan.Collector.entered`) from a copy (`-ivfsoverlay`, under the path the first run named, so the line markers name the
same files) that starts by saving each product macro and redefining it as itself (`#define sinf sinf`: still defined
for `#ifdef`, but it expands to its own name) and ends by restoring it. Product text is read as it is: its include
guards, `#if`s and `#error`s behave as in the compile. A product macro whose body is only numbers, strings and
punctuators (`_POSIX_C_SOURCE 200809L`, a config file name) produces no name, and a header's `#if` reads its value:
it stays as it is. The product macros are the ones `cscan` reads from the first run (`Collector.macros`), never a
second reader. The run keeps every flag of the compile, the sealed warnings and `-Werror` too: a copy is found through
the same include directory as its original, so a toolchain header stays a system header. A run the compiler refuses
fails the action, and so does a run whose first line marker names another file than the first run's (the compile
command of another unit). A unit with no product macro that could rename anything, or no toolchain or vendored
header, has an empty second run.
"""

import argparse
import importlib.util
import json
import os
import subprocess
import sys
import tempfile

SAVE = '#pragma push_macro("{0}")\n#ifdef {0}\n#undef {0}\n#define {0} {0}\n#endif\n'
RESTORE = '#pragma pop_macro("{0}")\n'


def load_cscan(path):
    spec = importlib.util.spec_from_file_location("cscan", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def renaming(cscan, rest):
    """The body of a product `#define` (the text after its name) can make a name: it is empty or has an identifier."""
    body = rest.split(")", 1)[1] if rest.startswith("(") else rest
    found = [kind for kind, _ in cscan.tokens(body)]
    return not found or "ident" in found


def product_names(cscan, collector):
    """The names of the product's own `#define`s that can rename a name, sorted."""
    return sorted({name for directive, name, _file, _line, gate, rest, _path in collector.macros
                   if directive == "define" and name and not gate and renaming(cscan, rest)})


def read(path):
    try:
        with open(path, "rb") as handle:
            return handle.read().decode("utf-8", "replace")
    except OSError as error:
        raise SystemExit("facts_inert: header %s, entered by the first run, cannot be read: %s" % (path, error)) from error


def wrapped(text, names):
    return "".join(SAVE.format(name) for name in names) + text + "\n" + "".join(
        RESTORE.format(name) for name in reversed(names))


def overlay(paths, names, scratch):
    """Write the inert copy of each header and the overlay that maps its path to it; return the overlay's path."""
    roots = []
    for index, path in enumerate(paths):
        copy = os.path.join(scratch, "%d.h" % index)
        with open(copy, "w", encoding="utf-8") as handle:
            handle.write(wrapped(read(path), names))
        roots.append({"type": "file", "name": os.path.abspath(path), "external-contents": copy})
    found = os.path.join(scratch, "overlay.yaml")
    with open(found, "w", encoding="utf-8") as handle:
        json.dump({"version": 0, "use-external-names": False, "roots": roots}, handle)
    return found


def preprocess(command, paths, names, out):
    with tempfile.TemporaryDirectory(prefix="inert-") as scratch:
        argv = command + ["-E", "-ivfsoverlay", overlay(paths, names, scratch), "-o", out]
        done = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
    if done.returncode != 0:
        raise SystemExit("facts_inert: the second preprocessor run of %s failed (exit %d):\n%s"
                         % (out, done.returncode, "\n".join(done.stderr.splitlines()[-20:])))


def unit_file(cscan, path):
    """The file a run preprocessed: the name its first line marker gives."""
    with open(path, "rb") as handle:
        for raw in handle:
            found = cscan._MARKER.match(raw.decode("utf-8", "replace").rstrip("\n"))
            if found:
                return found.group(2)
    return None


def same_unit(cscan, first, second):
    if unit_file(cscan, first) != unit_file(cscan, second):
        raise SystemExit("facts_inert: the second run preprocessed %s, the first run %s: the compile command is not this "
                         "unit's" % (unit_file(cscan, second), unit_file(cscan, first)))


def run(args, command):
    cscan = load_cscan(args.cscan)
    try:
        output_root = cscan.OutputRoot.of_output(args.out)
    except ValueError as error:
        raise SystemExit("facts_inert: %s" % error) from error
    try:
        collector = cscan.Collector(args.system_root, args.vendor_marker, args.gate_marker, output_root,
                                    product_cell=args.product_cell, product_root=args.product_root)
        collector.scan(cscan.read_text(args.preprocessed))
    except ValueError as error:   # a cell root or a path that is no source of the cell (#402)
        raise SystemExit("facts_inert: %s" % error) from error
    names = product_names(cscan, collector)
    paths = sorted({path for _, path in collector.entered})
    if names and paths:
        preprocess(command, paths, names, args.out)
        same_unit(cscan, args.preprocessed, args.out)
    else:
        with open(args.out, "w", encoding="utf-8"):
            pass


def main(argv):
    if "--" not in argv:
        raise SystemExit("facts_inert: no compile command after --")
    split = argv.index("--")
    parser = argparse.ArgumentParser(prog="facts_inert", allow_abbrev=False)
    parser.add_argument("--cscan", required=True, help="path of cscan.py")
    parser.add_argument("--system-root", action="append", default=[])
    parser.add_argument("--vendor-marker", action="append", default=[])
    parser.add_argument("--gate-marker", action="append", default=[])
    parser.add_argument("--product-cell", required=True, help="the cell of the target whose unit this is (#361)")
    parser.add_argument("--product-root", required=True,
                        help="the directory of that cell, as Buck2 renders its cell root for the action (#402)")
    parser.add_argument("--preprocessed", required=True, help="the unit's first run (`clang -E -dD`)")
    parser.add_argument("--out", required=True)
    command = argv[split + 1:]
    if not command:
        raise SystemExit("facts_inert: no compile command after --")
    run(parser.parse_args(argv[:split]), command)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
