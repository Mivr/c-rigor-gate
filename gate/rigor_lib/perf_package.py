"""The generated package `gate-perf/` (T090): one `c_perf` per perf target, with the gate-held driver sources.

Written after `assemble` into the scaffold cell (#362, `grade_packages`: `grade/<cell>/gate-perf/`), never into the
product's directory. `perf_gate` builds the `<name>_perf` targets; `c_mutants` of a module lists them in `perf`
(grade_mutants).
"""

from rigor_lib import grade_packages
from rigor_lib.errors import InternalError
from rigor_lib.perf_policy import PACKAGE


def _list(items):
    return "[%s]" % ", ".join('"%s"' % item for item in items)


def build_file_text(targets):
    calls = ['c_perf(\n    name = "%s",\n    module = "%s",\n    srcs = %s,\n    sizes = %s,\n    seed = %d,\n)\n'
             % (t.name, t.module, _list(t.srcs), "[%s]" % ", ".join(str(n) for n in t.sizes), t.seed) for t in targets]
    return 'load("@gate//rules:c.bzl", "c_perf")\n\n' + "\n".join(calls)


def write(tree, targets):
    """Write the package of the grading tree `tree` (BUCK and the sources)."""
    files = {grade_packages.BUILD_FILE: build_file_text(targets).encode("utf-8")}
    for target in targets:
        for path, data in target.files:
            if path in files and files[path] != data:
                raise InternalError("perf sources: %s is two different files (target %s)" % (path, target.name))
            files[path] = data
    grade_packages.write(tree, PACKAGE, list(files.items()))


def remove(tree):
    grade_packages.remove(tree, PACKAGE)
