"""What `mutants` and `mutants-witness` mutate, against which tests (#359: the pure half of grade_mutants).

The planner (grade_mutants) reads the layout of a tree from Buck2 (`read_layout`) and writes it into its plan
(`layout_document`); `plan` decides from it, and the policy, which modules get mutants. The judges (mutants_judge)
decide again from the same document, so the findings about modules that cannot be mutated are a judgement of files.
"""

import hashlib
import re
from dataclasses import dataclass

from rigor_lib import perf_policy
from rigor_lib.findings import finding

PACKAGE_DIR = "gate-mutants"
PERF_KIT = "gate//ctest:perf"   # the harness has a main of its own: never linked into a test


@dataclass(frozen=True)
class Layout:
    libs: frozenset      # c_library labels ("//pkg:name")
    binaries: frozenset  # c_binary labels
    tests: frozenset     # c_test labels
    deps: dict           # label -> tuple of direct dependency labels of the product's own cell
    external: frozenset = frozenset()  # libraries of other cells ("gate//third_party/..:x"), linkable like libs
    links: dict = None   # label -> direct `deps` + `exported_deps` of every cell: what the tests link (T070)
    apart: frozenset = frozenset()  # the tests of declared integration and simulation packages: no module's own tests
    sourceless: frozenset = frozenset()  # libraries whose `mutsrc` lists no source: generated or header-only code


@dataclass(frozen=True)
class Module:
    label: str
    tests: tuple   # c_tests of the module's own package that depend on the module directly (`own_tests`)
    deps: tuple    # libraries linked into those tests besides the module (any cell), dependents first
    perf: tuple = ()   # ((`//x:y_perf` target, class), ...) the policy declares for the module (T090), sorted


@dataclass(frozen=True)
class Plan:
    modules: list
    findings: list


def _link_deps(layout, module, tests, extra=(), skip=()):
    """What the module's tests link besides the module, as `(deps, unresolved)`. `deps` is the closure of their
    deps and of the module's over every library of the layout, first-party or from another cell (third-party
    ones included), without the module; a library comes before the ones it depends on (static archives, one
    pass). `unresolved` lists the labels reached that are no library of the layout: never dropped silently."""
    linkable = layout.libs | layout.external
    wanted = set()
    unresolved = set()
    links = layout.deps if layout.links is None else layout.links
    stack = [d for t in tests for d in links[t]] + list(links[module]) + [d for b in extra for d in links[b]]
    while stack:
        label = stack.pop()
        if label == module or label in wanted or label in unresolved or label in skip:
            continue
        if label in linkable:
            wanted.add(label)
            stack.extend(links[label])
        else:
            unresolved.add(label)
    order = []

    def visit(label):  # post-order over the library graph: dependencies are emitted first
        if label in order:
            return
        for dep in sorted(links[label]):
            if dep in wanted:
                visit(dep)
        order.append(label)
    for label in sorted(wanted):
        visit(label)
    return tuple(reversed(order)), tuple(sorted(unresolved))


def _package(label):
    """`//pkg:name` -> `//pkg` (the cell and the package of a label)."""
    return label[:label.index(":")]


def direct_tests(layout, module):
    """Every `c_test` of the product that lists MODULE directly in its `deps`, sorted."""
    return tuple(sorted(t for t in layout.tests if module in layout.deps[t]))


def own_tests(layout, module):
    """The tests MODULE's mutants run against: the `c_test`s of the module's own package (same cell, same
    package: what `rules/mutate.bzl` `_own_package` calls the module's own tests) that list it directly in
    `deps`, sorted. A test of another package is not one of them, however directly it lists the module: the
    module's mutant runs would then be keyed on everything that test links. A test of a package the product
    declares an integration or simulation package (`layout.apart`, docs/decoupling.md) is never one of them."""
    return tuple(t for t in direct_tests(layout, module)
                 if _package(t) == _package(module) and t not in layout.apart)


def perf_binary(target):
    """The `c_perf` binary behind a `<name>_perf` target label."""
    return target[:-len(perf_policy.SUFFIX)]


def _perf_package(label):
    return label.startswith("//%s:" % perf_policy.PACKAGE)   # the gate's own perf binaries (perf_package)


def mutated(layout, listed):
    """The sorted modules mutation applies to, by the facts of LAYOUT: the product libraries the policy lists
    (LISTED, its module labels) that have a source to mutate."""
    return sorted(label for label in layout.libs
                  if label in listed and label not in layout.sourceless and not _perf_package(label))


def _module(layout, label, perf, found):
    """The Module of LABEL, or None when it cannot be mutated; FOUND gets the findings that say why.
    `module-without-tests`: no test of the module's own package lists it, so nothing may kill its mutants
    (`foreign_tests` counts the tests of other packages that list it; they do not count)."""
    tests = own_tests(layout, label)
    if not tests:
        found.append(finding("module-without-tests", module=label, foreign_tests=len(direct_tests(layout, label))))
        return None
    classes = perf.get(label, {})
    found.extend(finding("perf-target-unknown", module=label, target=target)
                 for target in sorted(classes) if perf_binary(target) not in layout.binaries)
    classes = {t: c for t, c in classes.items() if perf_binary(t) in layout.binaries}
    linked, unresolved = _link_deps(layout, label, tests, [perf_binary(t) for t in classes], (PERF_KIT,))
    found.extend(finding("unresolved-link-dep", module=label, dep=dep) for dep in unresolved)
    return None if unresolved else Module(label, tests, linked, tuple(sorted(classes.items())))


def plan(layout, listed, perf=None):
    """Which modules get mutants, with which tests; and the findings about modules that cannot.
    LISTED is the policy's module labels. `perf` is the policy's {module: {perf target: class}} (T090): the
    modules that have entries also run those perf targets for their survivors, so what the perf binaries link is
    linked into the mutants too."""
    found = [finding("module-not-in-policy", module=label) for label in sorted(layout.libs | layout.binaries)
             if label not in listed and not _perf_package(label)]
    wanted = mutated(layout, listed)
    modules = [m for m in (_module(layout, label, perf or {}, found) for label in wanted) if m is not None]
    if not wanted:
        found.append(finding("no-mutated-modules"))
    return Plan(modules, found)


def target_name(module):
    """The `c_mutants` target of a module. Derived from the module's label alone, never from its position in the
    grading: the name is part of every output path of the target's actions, so a position in it would change the
    action keys (and miss the cache) whenever a module is added or removed before it (T121). The hash keeps two
    labels that sanitise to the same text apart."""
    digest = hashlib.sha256(module.label.encode("utf-8")).hexdigest()[:8]
    return "m_%s_%s" % (re.sub(r"[^A-Za-z0-9_]", "_", module.label.lstrip("/")), digest)


def target_label(module):
    return "//%s:%s" % (PACKAGE_DIR, target_name(module))


def _list(items):
    return "[\n%s    ]" % "".join('        "%s",\n' % item for item in items)


def build_file_text(modules):
    calls = []
    for i, m in enumerate(modules):
        if m.perf:  # T090: the module's perf targets run for the survivors
            calls.append('c_mutants(\n    name = "%s",\n    module = "%s",\n    tests = %s,\n    perf = %s,\n    deps = %s,\n)\n'
                         % (target_name(m), m.label, _list(m.tests), _list([t for t, _ in m.perf]), _list(m.deps)))
        else:
            calls.append('c_mutants(\n    name = "%s",\n    module = "%s",\n    tests = %s,\n    deps = %s,\n)\n'
                         % (target_name(m), m.label, _list(m.tests), _list(m.deps)))
    return 'load("@gate//rules:c.bzl", "c_mutants")\n\n' + "\n".join(calls)


def policy_text(modules):
    """The `rigor mutants` policy of MODULES."""
    return "\n".join('[module."%s"]\n' % target_label(m)
                     + "".join('[module."%s".perf."%s"]\nclass = "%s"\n' % (target_label(m), t, c) for t, c in m.perf)
                     for m in modules)


def layout_document(layout):
    """The layout as JSON (sets sorted, tuples as lists): the planner's record of what Buck2 said."""
    return {"libs": sorted(layout.libs), "binaries": sorted(layout.binaries), "tests": sorted(layout.tests),
            "deps": {label: list(deps) for label, deps in sorted(layout.deps.items())},
            "external": sorted(layout.external),
            "links": None if layout.links is None else {label: list(deps) for label, deps in sorted(layout.links.items())},
            "apart": sorted(layout.apart), "sourceless": sorted(layout.sourceless)}


def layout_of(document):
    """The Layout of a `layout_document`."""
    links = document["links"]
    return Layout(frozenset(document["libs"]), frozenset(document["binaries"]), frozenset(document["tests"]),
                  {label: tuple(deps) for label, deps in document["deps"].items()}, frozenset(document["external"]),
                  None if links is None else {label: tuple(deps) for label, deps in links.items()},
                  frozenset(document["apart"]), frozenset(document["sourceless"]))
