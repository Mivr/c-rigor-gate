"""The gate's generated packages of a grade (#362): `grade/<cell>/<package>/` of the gate-owned scaffold root cell, beside
the product's cell and never in its directory.

`structure` writes `gate-structure` (one `c_structure` per module), `oracle` writes `gate-oracle`, `perf` and `mutants`
write `gate-perf` and `gate-mutants`, each after `assemble`. No file of the product's directory is written during a grade
(`grade_context.require_unwritten`), so `buckfiles` judges exactly the bytes the build reads. The generated `.buckconfig`
names the directory in the root key `rigor.grade_root` (rules/grade_packages.bzl): a product target is visible to the
generated packages of its own cell's grade, and the gate macros there read `//pkg:name` as the product's, so the
generated BUCK files read as they did when the gate wrote them into the product's directory.

Labels. Results name a target of `gate-mutants`, `gate-perf` and `gate-oracle` as before (`//gate-perf:x_perf`, the
packages of `SHOWN`). Buck2 is handed its real label (`label`: `project//grade/<cell>/gate-perf:x_perf`), and the labels
Buck2 prints of one are written back (`shown`). So that this spelling stays the gate's, the product may not have a
top-level directory of one of those names when the gate writes the package (`write` refuses it, exit 2, as before #362).
The targets of `gate-structure` are never named in a result. A product reaches none of these targets: `buckfiles` refuses
every label with a cell, and a generated target is visible only to the generated packages of its own grade.
"""

import os
import re
import shutil

from rigor_lib import cells, grade_context, grade_tree
from rigor_lib.errors import InternalError

SHOWN = ("gate-mutants", "gate-perf", "gate-oracle")
STRUCTURE = "gate-structure"
# The graph engine's (#364): the evidence of stage E1 in the other modes (graph_evidence) and the judges of J1
# (graph_judges). Their targets are never named in a result.
EVIDENCE = "gate-evidence"
JUDGES = "gate-judges"
PACKAGES = SHOWN + (STRUCTURE, EVIDENCE, JUDGES)
BUILD_FILE = "BUCK"
_WRITTEN = re.compile(r"//(%s)(?=[:/]|$)" % "|".join(re.escape(name) for name in PACKAGES))


def starlark_string(text):
    """`text` as a Starlark string literal that Buck2 reads back as `text`: printable ASCII as is (`"` and `\\`
    escaped), any other character as `\\uXXXX` or `\\UXXXXXXXX`. A lone surrogate (a name that is not UTF-8) has no
    Starlark spelling: an internal error."""
    if not isinstance(text, str):
        raise InternalError("not a string: %r" % (text,))
    spelled = []
    for char in text:
        code = ord(char)
        if char in "\"\\":
            spelled.append("\\" + char)
        elif 0x20 <= code < 0x7f:
            spelled.append(char)
        elif 0xd800 <= code < 0xe000:
            raise InternalError("no Starlark string holds %r" % (text,))
        elif code < 0x10000:
            spelled.append("\\u%04x" % code)
        else:
            spelled.append("\\U%08x" % code)
    return '"%s"' % "".join(spelled)


def directory(tree):
    """`<tree>/grade/<cell>`: the generated packages of the product cell of `tree`."""
    return os.path.join(tree, cells.GRADE, grade_context.tree_cell(tree))


def write(tree, package, files):
    """Write the generated package `package` of `tree`: `files` is [(path in the package, bytes)], `BUCK` among them.
    Returns {path: sha256}. Refuses a package that exists, and a product directory of a `SHOWN` name: its labels would
    be spelled like the generated ones."""
    if package not in PACKAGES:
        raise InternalError("not a generated package: %r" % (package,))
    if package in SHOWN and os.path.lexists(os.path.join(grade_context.product_dir(tree), package)):
        raise InternalError("the product has a directory %s, the name of a package the gate generates" % package)
    root = directory(tree)
    if os.path.lexists(os.path.join(root, package)):
        raise InternalError("%s exists in the grading tree before the gate package was written" % package)
    if BUILD_FILE not in [path for path, _ in files]:
        raise InternalError("a generated package without a %s file: %s" % (BUILD_FILE, package))
    return {path: grade_tree.write_file(root, package + "/" + path, data, 0o644) for path, data in files}


def exists(tree, package):
    return os.path.isdir(os.path.join(directory(tree), package))


def remove(tree, package):
    shutil.rmtree(os.path.join(directory(tree), package), ignore_errors=True)


def label(text, tree):
    """The real label (or pattern) of a generated target as Buck2 takes it: `//gate-perf:x_perf` ->
    `project//grade/<cell>/gate-perf:x_perf`; anything that is not of a generated package is an internal error."""
    if not isinstance(text, str) or not _WRITTEN.match(text):
        raise InternalError("not a label of a generated package: %r" % (text,))
    return "%s/%s/%s" % (cells.grade_root(), grade_context.tree_cell(tree), text[2:])


def shown(text, tree):
    """Buck2's output (labels already written for results, `cells.displayed`) with every label of a `SHOWN` package of
    the tree's grade written as results write it (`root//gate-perf:x_perf`). Nothing else changes."""
    prefix = re.escape("%s/%s/" % (cells.grade_root(), grade_context.tree_cell(tree)))
    names = "|".join(re.escape(name) for name in SHOWN)
    return re.sub(r"(?<![A-Za-z0-9_.-])%s(?=(%s)[:/])" % (prefix, names), cells.DISPLAY + "//", text)
