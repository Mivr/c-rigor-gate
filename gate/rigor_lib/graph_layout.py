"""Stage Q of the graph engine (#364, docs/design/grade-graph.md 2.3): one `buck2 uquery` for what the in-process engine
asks in many.

The in-process planners of the gates up to `tests-stub` ask Buck2 `kind(PATTERN, //...)` once per rule kind, some for the
labels alone and some with `--output-format json --output-attribute REGEX`. Stage Q asks once, for the union of those
patterns with the union of the attributes and `buck.type`, and `Layout` answers each of those queries from it: the targets
whose rule type the pattern matches (Buck2's `kind` is an unanchored regex search, as `re.search`), each with exactly the
attributes the query's own regex selects. Every pattern and regex is the planner's own (`QUERIES`), so an answer is the
one Buck2 gave the planner. Labels come back as `grade_build.run_buck` writes them for results (`root//...`).

Part (b) adds the queries of the later planners: `fuzz` (`fuzz_run`), `sim` (`sim_merge`) and the layout `mutants` and
`witness-tests` read (`grade_mutants.read_layout`: `ctest_results`, the libraries, binaries, tests and `mutsrc` of the
product with their deps and sources, the binaries behind `fuzz_run` and `sim_run`). That layout also holds the `c_perf`
targets of `gate-perf` while the package exists, so the graph engine writes it before Q (`perf`), and the libraries of
other cells the product reaches, which `grade_mutants.add_external` asks for in turn: Q holds every library of the gate
cell's packages a product may name (`EXTERNAL`, `external`), and a library elsewhere is asked for as before (`mutants`).
"""

import re
from dataclasses import dataclass

from rigor_lib import cells, grade_build, grade_packages, jsonio, perf_policy
from rigor_lib.errors import InternalError

TYPE = "buck.type"
_TAIL = 500

# Every `kind()` pattern and attribute regex the planners of `facts` (grade_checks), `build` (grade_build), `structure` and
# `mode-divergence` (grade_structure) and the sanitizer modes (grade_sanmodes) use, as they write them.
FACTS = "c_facts"
ANDROID_FACTS = "c_android_facts"
ANDROID_SO = "android_so"
APK_CHECK = "'^apk_check$'"
RESULTS = "ctest_results"
STRUCTURE_FACTS = '"^(c_facts|c_android_facts)$"'
MUTSRC = "mutsrc"
TWINS = ("c_san_facts", "c_msan_facts", "c_tsan_facts")
# Part (b): `fuzz`, `sim` and the layout of `mutants` (grade_mutants.read_layout).
FUZZ = "fuzz_run"
SIM = "sim_merge"
SIM_RUN = "sim_run"
MODULES = "'^(cxx_library|cxx_binary|cxx_test|mutsrc)$'"
BINARIES = "cxx_binary"
PERF_PATTERNS = (MODULES, BINARIES)    # the queries of the layout that also cover `gate-perf`
PATTERNS = (FACTS, ANDROID_FACTS, ANDROID_SO, APK_CHECK, RESULTS, STRUCTURE_FACTS, MUTSRC) + TWINS + (FUZZ, SIM, SIM_RUN,
                                                                                                      MODULES, BINARIES)
STRUCTURE_ATTRIBUTES = "^(kind|srcs|facts_deps|unit|facts_name)$"
HEADERS = "^headers$"
RESULTS_ATTRIBUTES = "^(test|threads)$"
BLOCKER_ATTRIBUTES = "^(facts_deps|system_libs|facts_name)$"
TEST_ATTRIBUTE = "^test$"
BINARY_ATTRIBUTE = "^binary$"
MODULE_ATTRIBUTES = "^(deps|exported_deps|srcs)$"
LINK_ATTRIBUTES = "^(deps|exported_deps)$"
ATTRIBUTES = (STRUCTURE_ATTRIBUTES, HEADERS, RESULTS_ATTRIBUTES, BLOCKER_ATTRIBUTES, TEST_ATTRIBUTE, BINARY_ATTRIBUTE,
              MODULE_ATTRIBUTES, LINK_ATTRIBUTES)
NAMES = ("binary", "deps", "exported_deps", "facts_deps", "facts_name", "headers", "kind", "srcs", "system_libs", "test",
         "threads", "unit")
# The libraries of other cells a product may reach (`grade_mutants.add_external`): those of the gate cell's packages
# that `buckfiles` lets a product name and the macros add (third-party libraries, `rt`, `ctest`, the runner and kit
# `c_sim` links), and their deps.
EXTERNAL_KINDS = "^(cxx_library|prebuilt_cxx_library)$"
EXTERNAL = ("gate//third_party", "gate//rt", "gate//ctest", "gate//sim")


def _unquoted(pattern):
    """The regex of a `kind()` pattern as Buck2 reads it: a quoted pattern without its quotes."""
    if len(pattern) >= 2 and pattern[0] == pattern[-1] and pattern[0] in "'\"":
        return pattern[1:-1]
    return pattern


def union_expression(perf=None):
    """The one query of stage Q; `perf`, the real pattern of `gate-perf` (`project//grade/<cell>/gate-perf/...`) while
    the package exists."""
    expression = "kind('%s', //...)" % "|".join("(?:%s)" % _unquoted(p) for p in PATTERNS)
    if perf is not None:
        expression += " + kind('%s', %s)" % ("|".join("(?:%s)" % _unquoted(p) for p in PERF_PATTERNS), perf)
    return expression + " + kind('%s', %s)" % (EXTERNAL_KINDS, " + ".join(cell + "/..." for cell in EXTERNAL))


def covered(label):
    """Whether Q answers for `label` as `kind(EXTERNAL_KINDS, set(label))` would: a label of a package under `EXTERNAL`."""
    package = label.partition(":")[0]
    return any(package == base or package.startswith(base + "/") for base in EXTERNAL)


def union_attributes():
    """Its attribute regex: `buck.type` and every attribute a planner's query selects (`NAMES`, which a unit test holds
    equal to what the regexes of `ATTRIBUTES` match)."""
    return "^(%s)$" % "|".join(re.escape(name) for name in (TYPE,) + NAMES)


@dataclass(frozen=True)
class Layout:
    """The answer of stage Q: {label: {attribute: value}}, `buck.type` included, of the product's targets (`targets`),
    of `gate-perf`'s (`perf`, labelled as results label them, `grade_packages.shown`) and of the libraries of `EXTERNAL`
    (`external`), or why the query failed."""
    targets: dict
    error: str = None
    perf: dict = None
    external: dict = None

    def labels(self, pattern):
        """`buck2 uquery 'kind(PATTERN, //...)'`, as `grade_build.result_targets` and the planners read it: sorted."""
        return sorted(self._matching(pattern))

    def attributes(self, pattern, regex):
        """`buck2 uquery 'kind(PATTERN, //...)' --output-format json --output-attribute REGEX`, parsed."""
        selected = re.compile(regex)
        return {label: {key: value for key, value in entry.items() if key != TYPE and selected.search(key)}
                for label, entry in self._matching(pattern).items()}

    def with_perf(self, pattern, regex=None):
        """As `labels` (or `attributes` with `regex`) of the product and `gate-perf` together: the planner's query over
        `//... + <gate-perf>/...` (`grade_mutants.read_layout`)."""
        merged = Layout({**self.targets, **(self.perf or {})}, self.error)
        return merged.labels(pattern) if regex is None else merged.attributes(pattern, regex)

    def libraries(self, labels):
        """`kind(EXTERNAL_KINDS, set(labels))` with `LINK_ATTRIBUTES`, for labels Q covers (`covered`)."""
        if self.error is not None:
            raise InternalError("buck2 uquery failed: %s" % self.error.strip()[-_TAIL:])
        outside = [label for label in labels if not covered(label)]
        if outside:
            raise InternalError("not a library stage Q asked for: %s" % outside)
        found = Layout(self.external or {}).attributes(EXTERNAL_KINDS, LINK_ATTRIBUTES)
        return {label: found[label] for label in labels if label in found}

    def _matching(self, pattern):
        if self.error is not None:
            raise InternalError("buck2 uquery failed: %s" % self.error.strip()[-_TAIL:])
        regex = re.compile(_unquoted(pattern))
        return {label: entry for label, entry in self.targets.items() if regex.search(entry[TYPE])}


PERF_SHOWN = cells.DISPLAY + "//gate-perf:"


def parse(text):
    """A Layout from the JSON stage Q printed (labels of `gate-perf` already as results write them); anything else is an
    internal error."""
    document = jsonio.strict_loads(text.encode("utf-8"))
    if not isinstance(document, dict):
        raise InternalError("odd query output from buck2")
    parts = ({}, {}, {})
    for label, entry in document.items():
        if not isinstance(entry, dict) or not isinstance(entry.get(TYPE), str):
            raise InternalError("odd query output from buck2 for %r" % (label,))
        part = 1 if label.startswith(PERF_SHOWN) else 0 if label.startswith(cells.DISPLAY + "//") else 2
        parts[part][label] = entry
    return Layout(parts[0], None, parts[1], parts[2])


def query(tree, flags=()):
    """Stage Q in `tree`: a Layout, or one that holds Buck2's stderr when the query failed (every planner query evaluates
    every package of `//...`, so it would have failed in the same way). `flags` are the grade's configuration flags
    (every command of a tree has the same, so its daemon keeps one configuration)."""
    perf = None
    if grade_packages.exists(tree, perf_policy.PACKAGE):
        perf = grade_packages.label("//%s/..." % perf_policy.PACKAGE, tree)
    code, out, err = grade_build.run_buck(tree, ["uquery", union_expression(perf), "--output-format", "json",
                                                 "--output-attribute", union_attributes()] + list(flags))
    if code != 0:
        return Layout({}, err or "exit %d" % code)
    return parse(grade_packages.shown(out, tree) if perf is not None else out)
