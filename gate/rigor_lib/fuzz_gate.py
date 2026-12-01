"""`rigor fuzz`: the verdict on the fuzz runs of a product (T126, P003 §7.2, G23). Run by `rigor grade` as the gate `fuzz` (grade_fuzz.py, T129).

    rigor fuzz --results DIR --policy P.toml --facts DIR [--applicability T.json] [--regressions R.json]
               [--product-cell C --product-root ./C] [--out F]

What must be fuzzed is decided from computed facts (#34): every module whose row of the applicability table (`T.json`,
docs/profiles.md; `rigor grade` always passes the one its `applicability` gate wrote) holds the technique `fuzz`, which
is the F-parser fact: an exported function with a byte-buffer parameter followed by a length. A declared profile cannot
take a module out. The policy (gate-owned, the same `policy.toml` the other gates read; only these keys are read here)
can only add:

    [module."//pkg:name"]
    fuzz = true            # the module must be fuzzed: some c_fuzz target lists it in `deps`
    profile = ["parser"]   # the same, without `fuzz = true` (T127); `fuzz_runs` then applies as well
    fuzz_runs = 200000     # optional: the budget the run must have completed (default DEFAULT_RUNS, at most MAX_RUNS)

The results directory (flat; anything else in it is exit 2) is what the `c_fuzz` action produced, collected by the
caller: `index.json` = `{"<target label>": "<id>"}` and, per id, `<id>.stats.json`, `<id>.verdict`, `<id>.report`,
`<id>.replayed` (the sha256 of every replayed corpus file, one per line) and optionally `<id>.crash` (the reproducer,
whose sha256 must match the stats). `R.json` is gate-owned: `{"<target label>": ["<sha256>", ...]}`, the inputs that once
crashed. Findings are errors unless noted (docs/fuzz.md): `fuzz-missing`, `fuzz-harness-no-call`, `fuzz-crash`,
`fuzz-not-run`, `fuzz-short`, `fuzz-regression-missing`, and the info `fuzz-empty-corpus`. Counts go to metadata only.
Every malformed input is exit 2; the text of a crash report is the product's, so nothing in it is (#411).
"""

import os
import re
from dataclasses import dataclass

from rigor_lib import applicability, cells, cscan, facts_data, grade_policy, jsonio, policy_check, role_judge
from rigor_lib.errors import InternalError
from rigor_lib.findings import SEVERITY_INFO, GateResult, finding
from rigor_lib.judge_io import OPTIONAL, REQUIRED
from rigor_lib.runner import gate_handler

GATE_ID = "fuzz"
GATES = (GATE_ID,)
# The judge of `rigor grade` (#359, docs/judges.md); `plan` is what grade_fuzz learned from Buck2: {"query": "ok" |
# "failed", "targets": [c_fuzz run labels as results write them], "failed": [those that did not build], "product_cell":
# the cell they were built in, whose directory `./<cell>` a crash's frame names files under (#402)}.
ROLES = {"task": REQUIRED, "plan": OPTIONAL, "policy": OPTIONAL, "applicability": OPTIONAL, "facts": OPTIONAL,
         "results": OPTIONAL, "regressions": OPTIONAL}
PARSER = "parser"   # a module with this profile must be fuzzed (T127, P003 §4)
DEFAULT_RUNS = 200000   # the same as FUZZ_DEFAULT_RUNS / FUZZ_MAX_RUNS in rules/fuzz.bzl (a unit test compares them)
MAX_RUNS = 2000000
INDEX = "index.json"
_SHA = re.compile(r"[0-9a-f]{64}")
_ID = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]*")
_VERDICT = re.compile(r"pass|fail rc=[0-9]+")
_FRAME = re.compile(r"\s+#[0-9]+ 0x[0-9A-Za-z]+ in (.+?)(?: \([^()]*\))?")
_WHERE = re.compile(r"(.* )?([^ ]+?)(:[0-9]+(?::[0-9]+)?)")
_STATS_KEYS = {"runs_done", "corpus_files", "replayed", "phase", "reproducer_sha256"}
_SUFFIXES = (".stats.json", ".verdict", ".report", ".replayed", ".crash")
_FRAME_LIMIT = 300


@dataclass(frozen=True)
class Result:
    """What one fuzz run produced (validated)."""
    label: str
    passed: bool
    runs_done: int
    corpus_files: int
    phase: str
    reproducer: str
    replayed: frozenset
    top_frame: str
    frame_refused: str


def _fail(where, why):
    raise InternalError("fuzz: %s: %s" % (where, why))


def _json(path):
    try:
        return jsonio.strict_loads(jsonio.read_bytes(path))
    except (ValueError, UnicodeDecodeError) as exc:
        raise InternalError("%s is not valid JSON: %s" % (path, exc)) from exc


def _text(path):
    try:
        return jsonio.read_bytes(path).decode("utf-8")
    except UnicodeDecodeError as exc:
        raise InternalError("%s is not UTF-8: %s" % (path, exc)) from exc


def load_policy(path, applicable=None):
    """{module label: budget in runs} of the modules that must be fuzzed: every module the applicability table
    APPLICABLE (a loaded table, or None) gives the technique `fuzz`, and the policy's `fuzz = true` or declared `parser`
    profile."""
    from_facts = frozenset() if applicable is None else frozenset(
        applicability.with_technique(applicable, applicability.FUZZ))
    modules = grade_policy.load_document(path).get("module", {})
    if not isinstance(modules, dict):
        _fail("policy", "[module] must be a table of tables")
    required = {}
    for label, table in modules.items():
        if not isinstance(table, dict):
            _fail("policy", "module %s must be a table" % label)
        if "fuzz" in table and type(table["fuzz"]) is not bool:
            _fail("policy", "module %s: fuzz must be true or false" % label)
        runs = table.get("fuzz_runs")
        if runs is not None and (type(runs) is not int or not 1 <= runs <= MAX_RUNS):
            _fail("policy", "module %s: fuzz_runs must be an integer in [1, %d]" % (label, MAX_RUNS))
        must = table.get("fuzz", False) or PARSER in (policy_check.declared_profiles(label, table) or ()) \
            or label in from_facts
        if runs is not None and not must:
            _fail("policy", "module %s: fuzz_runs without fuzz = true or the parser profile" % label)
        if must:
            if not facts_data.LABEL.fullmatch(label):
                _fail("policy", "odd module label %r" % label)
            required[label] = DEFAULT_RUNS if runs is None else runs
    for label in sorted(from_facts - set(required)):
        required[label] = DEFAULT_RUNS
    return required


def load_regressions(path):
    """{target label: set of sha256}; {} without a file."""
    if path is None:
        return {}
    document = _json(path)
    if not isinstance(document, dict):
        _fail(path, "must be an object of target label -> list of sha256")
    found = {}
    for label, shas in document.items():
        ok = isinstance(shas, list) and all(isinstance(s, str) and _SHA.fullmatch(s) for s in shas)
        if not facts_data.LABEL.fullmatch(label) or not ok or len(set(shas)) != len(shas):
            _fail(path, "bad entry for %r (a label and a list of distinct lowercase sha256)" % (label,))
        found[label] = set(shas)
    return found


def product_frame(text, root):
    """The frame with a source of the product's cell named relative to the cell, as every finding names it (#402): the
    compiler wrote the path Buck2 handed it, from the project root (`product/parse/parse.c`). Only a path that begins with
    the cell's directory goes through `cscan.ProductRoot.relative` (refused there: `PathRefused`); any other (the gate's,
    the toolchain's, an absolute one) stays as the compiler wrote it."""
    match = _WHERE.fullmatch(text)
    if not match or not root.holds(match.group(2)):
        return text
    return (match.group(1) or "") + root.relative(match.group(2)) + match.group(3)


def top_frame(report, root):
    """(frame, why): the symbolized top frame of the report (`function file:line:col`, `product_frame`), or '', and ''.
    The product writes the frame's path (`#line 1 "product/../x.c"` changes the line table, #411): a path that `holds` but
    that `relative` refuses is kept as written, with the helper's reason as `why`, so the crash is still `fuzz-crash` and
    never an error of the gate."""
    for line in report.split("\n"):
        match = _FRAME.fullmatch(line)
        if match:
            try:
                return product_frame(match.group(1), root)[:_FRAME_LIMIT], ""
            except cscan.PathRefused as error:
                return match.group(1)[:_FRAME_LIMIT], str(error)[:_FRAME_LIMIT]
    return "", ""


def _stats(path):
    stats = _json(path)
    if not isinstance(stats, dict) or set(stats) != _STATS_KEYS:
        _fail(path, "must be an object with exactly the keys %s" % sorted(_STATS_KEYS))
    for key in ("runs_done", "corpus_files", "replayed"):
        if type(stats[key]) is not int or stats[key] < 0:
            _fail(path, "%s must be a non-negative integer" % key)
    if stats["phase"] not in ("replay", "budget"):
        _fail(path, "phase must be replay or budget")
    sha = stats["reproducer_sha256"]
    if not isinstance(sha, str) or (sha != "" and not _SHA.fullmatch(sha)):
        _fail(path, "reproducer_sha256 must be empty or a lowercase sha256")
    if stats["replayed"] > stats["corpus_files"]:
        _fail(path, "replayed exceeds corpus_files")
    return stats


def _replayed(path, count):
    lines = _text(path).split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    if len(lines) != count or not all(_SHA.fullmatch(line) for line in lines):
        _fail(path, "must list exactly %d sha256 values, one per line" % count)
    return frozenset(lines)


def _check_consistent(label, passed, stats, crash_path):
    if passed and (stats["reproducer_sha256"] != "" or stats["phase"] != "budget" or stats["replayed"] != stats["corpus_files"]):
        _fail(label, "a passing verdict with a reproducer, a replay stop or a partial replay")
    if not passed and stats["phase"] == "budget" and stats["replayed"] != stats["corpus_files"]:
        _fail(label, "a budget-phase stop with a partial replay")
    if crash_path is not None:
        data = jsonio.read_bytes(crash_path)
        expected = jsonio.sha256_hex(data) if data else ""
        if expected != stats["reproducer_sha256"]:
            _fail(label, "the crash file does not match reproducer_sha256")


def load_result(directory, label, ident, root):
    base = os.path.join(directory, ident)
    stats = _stats(base + ".stats.json")
    verdict = _text(base + ".verdict").rstrip("\n")
    if not _VERDICT.fullmatch(verdict):
        _fail(base + ".verdict", "must be 'pass' or 'fail rc=N'")
    passed = verdict == "pass"
    crash = base + ".crash" if os.path.exists(base + ".crash") else None
    _check_consistent(label, passed, stats, crash)
    frame, refused = ("", "") if passed else top_frame(_text(base + ".report"), root)
    return Result(label, passed, stats["runs_done"], stats["corpus_files"], stats["phase"],
                  stats["reproducer_sha256"], _replayed(base + ".replayed", stats["replayed"]), frame, refused)


def load_results(directory, root):
    """{target label: Result}. The directory holds the index and the files of its ids, nothing else. `root`: the
    product's `cscan.ProductRoot`."""
    if not os.path.isdir(directory):
        _fail(directory, "results path is not a directory")
    index = _json(os.path.join(directory, INDEX)) if os.path.isfile(os.path.join(directory, INDEX)) else None
    if index is None:
        _fail(directory, "missing %s" % INDEX)
    ids = list(index.values()) if isinstance(index, dict) else []
    if not isinstance(index, dict) or len(set(ids)) != len(ids) or not all(
            facts_data.LABEL.fullmatch(k) and isinstance(v, str) and _ID.fullmatch(v) for k, v in index.items()):
        _fail(INDEX, "must map distinct ids to target labels (label -> id)")
    allowed = {INDEX} | {i + s for i in ids for s in _SUFFIXES}
    for name in sorted(os.listdir(directory)):
        full = os.path.join(directory, name)
        if name not in allowed or not os.path.isfile(full) or os.path.islink(full):
            _fail(full, "not a results file")
    return {label: load_result(directory, label, ident, root) for label, ident in sorted(index.items())}


def exports_of(facts):
    return frozenset().union(*(unit.defined for unit in facts.units)) if facts.units else frozenset()


def references_of(facts):
    return frozenset().union(*(unit.undefined for unit in facts.units)) if facts.units else frozenset()


def load_targets(facts_by_label, required):
    """{c_fuzz label: [required modules it lists in deps]} for every c_fuzz target, after checking the facts exist."""
    for label in sorted(required):
        if label not in facts_by_label:
            _fail("policy", "module %s has no facts" % label)
    return {label: [dep for dep in facts.deps if dep in required]
            for label, facts in sorted(facts_by_label.items()) if facts.kind == "c_fuzz"}


def structure_findings(facts_by_label, required, targets):
    """`fuzz-missing` and `fuzz-harness-no-call`: what the facts say, before anything ran."""
    found = []
    fuzzed = {dep for deps in targets.values() for dep in deps}
    for module in sorted(set(required) - fuzzed):
        found.append(finding("fuzz-missing", module=module))
    for label, deps in targets.items():
        called = references_of(facts_by_label[label])
        for module in deps:
            if not exports_of(facts_by_label[module]) & called:
                found.append(finding("fuzz-harness-no-call", target=label, module=module))
    return found


def run_findings(result, budget):
    """The findings of one run: a crash, or too few runs; the info for an empty corpus."""
    found = []
    if not result.passed:
        refused = {"frame_refused": result.frame_refused} if result.frame_refused else {}
        found.append(finding("fuzz-crash", target=result.label, phase=result.phase,
                             reproducer_sha256=result.reproducer, top_frame=result.top_frame, **refused))
    elif result.runs_done < budget:
        found.append(finding("fuzz-short", target=result.label))
    if result.corpus_files == 0:
        found.append(finding("fuzz-empty-corpus", severity=SEVERITY_INFO, target=result.label))
    return found


def regression_findings(regressions, results):
    """Every listed input must be among the replayed corpus files of its target (a stopped replay is `fuzz-crash`)."""
    found = []
    for label, shas in sorted(regressions.items()):
        result = results.get(label)
        if result is not None and not result.passed and result.phase == "replay":
            continue
        replayed = result.replayed if result is not None else frozenset()
        for sha in sorted(shas - replayed):
            found.append(finding("fuzz-regression-missing", target=label, sha256=sha))
    return found


def target_budget(deps, required):
    """The runs a target must complete: the largest budget of the required modules it fuzzes (the default for none)."""
    return max([required[m] for m in deps], default=DEFAULT_RUNS)


def judge_results(facts_by_label, required, results, regressions):
    targets = load_targets(facts_by_label, required)
    for label in sorted(set(results) - set(targets)):
        _fail(label, "a fuzz result for something that is not a c_fuzz target of the facts")
    found = structure_findings(facts_by_label, required, targets)
    for label, deps in targets.items():
        if label in results:
            found.extend(run_findings(results[label], target_budget(deps, required)))
        elif deps:
            found.append(finding("fuzz-not-run", target=label))
    found.extend(regression_findings(regressions, results))
    return found


def load_applicability(args):
    """The applicability table of `--applicability`, or None without it (callers that build args by hand may omit it)."""
    path = getattr(args, "applicability", None)
    return applicability.load_table(path) if path is not None else None


def run(args):
    required = load_policy(args.policy, load_applicability(args))
    facts_by_label = facts_data.load_facts_dir(args.facts)
    try:
        root = cscan.ProductRoot(args.product_root, args.product_cell)
    except ValueError as error:
        _fail("--product-root", str(error))
    results = load_results(args.results, root)
    regressions = load_regressions(args.regressions)
    found = judge_results(facts_by_label, required, results, regressions)
    metadata = {"required_modules": sorted(required),
                "targets": {label: {"runs_done": r.runs_done, "corpus_files": r.corpus_files,
                                    "replayed": len(r.replayed), "phase": r.phase}
                            for label, r in sorted(results.items())}}
    return GateResult(GATE_ID, found, metadata)


def facts_label(label):
    """`root//pkg:name` (a label of the product as results write it, `cells`) as the facts and the policy write it:
    `//pkg:name`."""
    return label[len(cells.DISPLAY):] if label.startswith(cells.DISPLAY + "//") else label


def judge(manifest):
    """The `fuzz` gate of a grade: not-applicable for a test author, query-failed, no-fuzz-targets, or the verdict over
    the collected runs without `fuzz-not-run` for a target that did not build (that is `fuzz-build-failed`)."""
    answer = role_judge.not_applicable(manifest, {"targets": {}})
    if answer is not None:
        return answer
    plan = manifest.data("plan")
    if plan["query"] != "ok":
        return GateResult(GATE_ID, [finding("query-failed")], {})
    table = manifest.optional("applicability")
    required = load_policy(manifest.path("policy"), applicability.load_table(table) if table else None)
    if not plan["targets"] and not required:
        return GateResult(GATE_ID, [finding("no-fuzz-targets", SEVERITY_INFO)], {"targets": {}})
    cell = plan["product_cell"]
    result = run(_Args(manifest.path("policy"), manifest.path("facts"), manifest.path("results"), table,
                       manifest.optional("regressions"), cell, cells.cell_root(cell)))
    skipped = {facts_label(label) for label in plan["failed"]}
    found = [item for item in result.findings if not (item["rule"] == "fuzz-not-run" and item.get("target") in skipped)]
    found.extend(finding("fuzz-build-failed", target=facts_label(label)) for label in plan["failed"])
    return GateResult(GATE_ID, found, result.metadata)


@dataclass(frozen=True)
class _Args:
    policy: str
    facts: str
    results: str
    applicability: str
    regressions: str
    product_cell: str
    product_root: str


def add_parser(subparsers):
    parser = subparsers.add_parser("fuzz", allow_abbrev=False,
                                   help="fuzz runs: required targets, crashes, budget, regression inputs")
    parser.add_argument("--results", required=True)
    parser.add_argument("--policy", required=True)
    parser.add_argument("--facts", required=True)
    parser.add_argument("--applicability", metavar="T.json",
                        help="the applicability table (docs/profiles.md): every module it gives `fuzz` must be fuzzed")
    parser.add_argument("--regressions")
    parser.add_argument("--product-cell", default=cells.DEFAULT,
                        help="the product's cell (`rigor grade` passes its own; default %(default)s)")
    parser.add_argument("--product-root", default=".",
                        help="the cell's directory as Buck2 renders it, `.` or `./<cell>` (`rigor grade`: `./<cell>`)")
    parser.add_argument("--out")
    parser.set_defaults(handler=gate_handler(run), gate_id=GATE_ID)
