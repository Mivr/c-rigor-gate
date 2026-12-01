"""Stage Q of the graph engine (#364, docs/design/grade-graph.md 2.3): one `buck2 uquery` for what the in-process engine
asks in many.

The in-process planners of the gates up to `tests-stub` ask Buck2 `kind(PATTERN, //...)` once per rule kind, some for the
labels alone and some with `--output-format json --output-attribute REGEX`. Stage Q asks once, for the union of those
patterns with the union of the attributes and `buck.type`, and `Layout` answers each of those queries from it: the targets
whose rule type the pattern matches (Buck2's `kind` is an unanchored regex search, as `re.search`), each with exactly the
attributes the query's own regex selects. Every pattern and regex is the planner's own (`QUERIES`), so an answer is the
one Buck2 gave the planner. Labels come back as `grade_build.run_buck` writes them for results (`root//...`).
"""

import re
from dataclasses import dataclass

from rigor_lib import grade_build, jsonio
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
PATTERNS = (FACTS, ANDROID_FACTS, ANDROID_SO, APK_CHECK, RESULTS, STRUCTURE_FACTS, MUTSRC) + TWINS
STRUCTURE_ATTRIBUTES = "^(kind|srcs|facts_deps|unit|facts_name)$"
HEADERS = "^headers$"
RESULTS_ATTRIBUTES = "^(test|threads)$"
BLOCKER_ATTRIBUTES = "^(facts_deps|system_libs|facts_name)$"
ATTRIBUTES = (STRUCTURE_ATTRIBUTES, HEADERS, RESULTS_ATTRIBUTES, BLOCKER_ATTRIBUTES)
NAMES = ("facts_deps", "facts_name", "headers", "kind", "srcs", "system_libs", "test", "threads", "unit")


def _unquoted(pattern):
    """The regex of a `kind()` pattern as Buck2 reads it: a quoted pattern without its quotes."""
    if len(pattern) >= 2 and pattern[0] == pattern[-1] and pattern[0] in "'\"":
        return pattern[1:-1]
    return pattern


def union_expression():
    """The one query of stage Q."""
    return "kind('%s', //...)" % "|".join("(?:%s)" % _unquoted(p) for p in PATTERNS)


def union_attributes():
    """Its attribute regex: `buck.type` and every attribute a planner's query selects (`NAMES`, which a unit test holds
    equal to what the regexes of `ATTRIBUTES` match)."""
    return "^(%s)$" % "|".join(re.escape(name) for name in (TYPE,) + NAMES)


@dataclass(frozen=True)
class Layout:
    """The answer of stage Q: {label: {attribute: value}}, `buck.type` included, or why the query failed."""
    targets: dict
    error: str = None

    def labels(self, pattern):
        """`buck2 uquery 'kind(PATTERN, //...)'`, as `grade_build.result_targets` and the planners read it: sorted."""
        return sorted(self._matching(pattern))

    def attributes(self, pattern, regex):
        """`buck2 uquery 'kind(PATTERN, //...)' --output-format json --output-attribute REGEX`, parsed."""
        selected = re.compile(regex)
        return {label: {key: value for key, value in entry.items() if key != TYPE and selected.search(key)}
                for label, entry in self._matching(pattern).items()}

    def _matching(self, pattern):
        if self.error is not None:
            raise InternalError("buck2 uquery failed: %s" % self.error.strip()[-_TAIL:])
        regex = re.compile(_unquoted(pattern))
        return {label: entry for label, entry in self.targets.items() if regex.search(entry[TYPE])}


def parse(text):
    """A Layout from the JSON stage Q printed; anything else is an internal error."""
    document = jsonio.strict_loads(text.encode("utf-8"))
    if not isinstance(document, dict):
        raise InternalError("odd query output from buck2")
    for label, entry in document.items():
        if not isinstance(entry, dict) or not isinstance(entry.get(TYPE), str):
            raise InternalError("odd query output from buck2 for %r" % (label,))
    return Layout(document)


def query(tree):
    """Stage Q in `tree`: a Layout, or one that holds Buck2's stderr when the query failed (every planner query evaluates
    every package of `//...`, so it would have failed in the same way)."""
    code, out, err = grade_build.run_buck(tree, ["uquery", union_expression(), "--output-format", "json",
                                                 "--output-attribute", union_attributes()])
    if code != 0:
        return Layout({}, err or "exit %d" % code)
    return parse(out)
