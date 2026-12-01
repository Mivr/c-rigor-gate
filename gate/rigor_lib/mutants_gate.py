"""`rigor mutants`: zero surviving mutants in every mutated module, and proof the generator was not blind.

Input is a directory of `c_mutants` reports (one `*.json` per module, see mutants_report) and a
gate-owned policy that lists the modules (`rigor grade` writes it):

    [module."//core:core_mutants"]     # label of the c_mutants target

There are no rigor levels (#31): every module is held to the same rules, and every finding below is an error.

Findings: survived-mutant (covered by an `equivalent-mutant` approval whose scope is the mutant
id), no-mutants (a source with functions but no mutants: the generator went blind), all-unviable,
unmutated-function (a function made by a macro or defined in a product header, which no mutant
can reach), unviable-ratio (more than a quarter of the generated mutants did not compile),
macro-hidden-code (a function body uses a macro defined by the product, whose expansion no mutant
can reach), crash-only-function / no-assert-kill-function (a function whose mutants no check failure ever
killed), crash-kill-ratio (a function with at least MIN_KILLS killed mutants more
than CRASH_RATIO_NUM/CRASH_RATIO_DEN of which were killed by a crash and not by a failed check: the tests
mostly check "does not crash"), baseline-red, harness-mismatch, missing-run, bad-results, bad-skip, module-not-in-policy,
policy-module-without-report, no-reports.

Perf kills (T090): a module table of the policy may carry `[module."label".perf."//x:y_perf"] class = "O(n)"`; the
reports then come with perf evidence (`--perf-results DIR`, mutants_perf) and a survivor that makes one of those
targets leave its class is `killed-perf` (counted as killed). Findings: perf-counter-unavailable, perf-baseline-bad,
perf-evidence-missing.
"""

import tomllib

from rigor_lib import approval_args, approvals, cscan, jsonio, mutants_perf, mutants_report, mutants_verdict
from rigor_lib.errors import InternalError
from rigor_lib.facts_data import LABEL
from rigor_lib.findings import GateResult, finding
from rigor_lib.perf_judge import CLASSES as PERF_CLASSES
from rigor_lib.runner import gate_handler

GATE_ID = "mutants"
# B11: a module whose mutants mostly fail to compile has been shaped to escape mutation testing.
MAX_UNVIABLE_PERCENT = 25
# T078 / B31 (R003 G6): `crash-kill-ratio`. Calibrated on the 13 annas-c module reports (562 functions with a
# kill, 7668 kills, 205 of them crashes): 503 functions are below 0.1, the honest maximum with 4+ kills is 0.42
# (a heap allocator), and the next ones are 0.57 and up. A function is flagged when it has at least MIN_KILLS
# kills and more than CRASH_RATIO_NUM/CRASH_RATIO_DEN of them are `killed-crash` (a majority of crashes).
# Integer arithmetic. A function with no check kill at all (ratio 1) is `crash-only-function`, not this rule.
MIN_KILLS = 4
CRASH_RATIO_NUM = 1
CRASH_RATIO_DEN = 2


def _policy_document(text, where):
    try:
        document = tomllib.loads(text)
    except ValueError as exc:
        raise InternalError("%s is not valid TOML: %s" % (where, exc)) from exc
    if set(document) != {"module"} or not isinstance(document["module"], dict):
        raise InternalError("policy: the only top-level table is [module.\"label\"]")
    for label, table in document["module"].items():
        if not LABEL.fullmatch(label) or not isinstance(table, dict) or set(table) - {"perf"}:
            raise InternalError("policy: module %r may only carry perf" % label)
        perf_classes(label, table)
    return document


def load_policy(path):
    """The sorted module labels. Gate-owned, so any defect is exit 2."""
    try:
        text = jsonio.read_bytes(path).decode("utf-8")
    except UnicodeDecodeError as exc:
        raise InternalError("%s is not valid TOML: %s" % (path, exc)) from exc
    return sorted(_policy_document(text, path)["module"])


def perf_classes(label, table):
    """{perf target label: class} of a module table's `perf` sub-tables: `[module."m".perf."//gate-perf:x_perf"]
    class = "O(1)"` (T090)."""
    perf = table.get("perf", {})
    if not isinstance(perf, dict):
        raise InternalError("policy: module %r: perf must be a table of tables" % label)
    found = {}
    for target, entry in perf.items():
        if not LABEL.fullmatch(target) or not isinstance(entry, dict) or set(entry) != {"class"} \
                or entry["class"] not in PERF_CLASSES:
            raise InternalError("policy: module %r perf %r needs exactly class = one of %s"
                                % (label, target, ", ".join(PERF_CLASSES)))
        found[target] = entry["class"]
    return found


def load_perf_classes(path):
    """{module label: {perf target: class}} of the policy's perf tables (T090)."""
    document = tomllib.loads(jsonio.read_bytes(path).decode("utf-8"))
    return {label: classes for label, table in document["module"].items()
            for classes in [perf_classes(label, table)] if classes}


def survivor_fields(label, mutant):
    return {"module": label, "id": mutant.id, "file": mutant.file, "line": mutant.line,
            "function": mutant.function, "operator": mutant.operator,
            "original": mutant.original, "replacement": mutant.replacement}


def blindness_findings(report, verdicts):
    found = []
    counts = {}
    for verdict in verdicts:
        counts[verdict.mutant.file] = counts.get(verdict.mutant.file, 0) + 1
    for source in report.sources:
        if source.functions and not counts.get(source.file):
            found.append(finding("no-mutants", module=report.label, file=source.file,
                                 functions=len(source.functions)))
    if not verdicts and not found:
        # A gate that mutates nothing must not pass: no source of this module produced a mutant.
        found.append(finding("no-mutants", module=report.label, file="*", functions=0))
    if verdicts and all(v.verdict == "unviable" for v in verdicts):
        found.append(finding("all-unviable", module=report.label, mutants=len(verdicts)))
    return found


def unviable_findings(report, verdicts):
    """More than 25 % of all generated mutants unviable (integer arithmetic, no rounding)."""
    unviable = sum(1 for v in verdicts if v.verdict == "unviable")
    if unviable * 100 <= MAX_UNVIABLE_PERCENT * len(verdicts) or unviable == len(verdicts):
        return []  # (all unviable has a finding of its own)
    return [finding("unviable-ratio", module=report.label, unviable=unviable, total=len(verdicts))]


HEADERS_DIR = "buck-headers"


# The action's output root as the grading host sees it (#324): the host does not know the working directory the mutant
# generator ran in, so only a path relative to it is in the output tree (`cscan.OutputRoot.relative_only`, the one walk).
# Only a path relative to the action is in the output tree here; loading this module never reads the working directory
# (#395, #403): a judge imports it.
OUTPUT_ROOT = cscan.OutputRoot.relative_only()


def header_paths(file):
    """Every reading of a file of the action's output root as a path in a Buck2 header tree: the components after each
    `buck-headers` segment, the first one first. A product directory may be named `buck-headers` too (#327), on either
    side of the tree's own segment, so no one segment is taken to be the tree's."""
    tree = cscan.output_tree(file, OUTPUT_ROOT)
    tail = tree[2] if tree is not None else []
    return ["/".join(tail[index + 1:]) for index, part in enumerate(tail[:-1]) if part == HEADERS_DIR]


def product_path(file, packages=frozenset()):
    """The product-relative path of a source the compiler saw through Buck2's header tree of the action's output root
    (`buck-out/.../buck-headers/annas/src/internal.h` is `annas/src/internal.h`): the first reading under one of
    `packages`, else the first reading. Any other path is shown as it is."""
    paths = header_paths(file)
    return next((path for path in paths if in_packages(path, packages)), paths[0] if paths else file)


# `rigor mutants` on its own judges reports of a project whose root cell holds the modules (the gate's own selftests);
# `rigor grade` names the product's cell of its tree (#361, `grade_mutants.judge`).
DEFAULT_PRODUCT_CELL = "root"
SYSTEM_ROOTS = ("/usr/",)  # the system's headers; the toolchain's own live in `toolchains//` of buck-out


def label_package(label):
    return label.split("//", 1)[1].split(":", 1)[0]


def product_packages(labels):
    """The packages of the labels of the product's own modules (written without a cell, `cscan.bind_label`)."""
    return frozenset(label_package(label) for label in labels if label.startswith("//"))


def in_packages(path, packages):
    return any(path == package or path.startswith(package + "/") for package in packages)


def outside_product(file, packages, product_cell):
    """True when a header is certainly not product code, by where the build put it: a cell other than `product_cell` (the
    cell the module was built in, #361) in the action's output root (`buck-out/v2/{gen,art}/<cell>/...`,
    `cscan.output_tree`, #324: `gate//third_party/**`, the toolchain's, the prelude's), a Buck2 header tree there whose
    product-relative path is under no package of the product (`psa/crypto_struct.h`), or an absolute path under the
    system's `/usr/`. An absolute path is never in the output root (the grading host does not know the action's working
    directory; Buck2 hands the compiler relative paths), whatever `buck-out` segments it has. A relative path outside the
    output root is a source of the module's cell by its product-relative path (`mutate/gen.py` names any other path through
    `cscan.ProductRoot.relative`, which refuses what is not the cell's, #402), so it is the product's whatever its
    directories are called: `external/`, `third_party/` (#412). Any other path stays reported (fail closed)."""
    if file.startswith("/"):
        return file.startswith(SYSTEM_ROOTS)
    tree = cscan.output_tree(file, OUTPUT_ROOT)
    if tree is None:
        return False
    _, cell, _ = tree
    if cell != product_cell:
        return True
    paths = header_paths(file)
    return bool(paths) and not any(in_packages(path, packages) for path in paths)


def skipped_findings(report, product_cell, packages=None):
    """A function the generator could not reach (made by a macro, or defined in a product header)
    is code the tests are never judged on: not allowed. A header outside the product is not
    product code and is not reported."""
    packages = product_packages([report.label]) if packages is None else packages
    found = []
    for source in report.sources:
        for name, file, reason in source.skipped:
            if reason == "header" and outside_product(file, packages, product_cell):
                continue
            found.append(finding("unmutated-function", module=report.label, source=source.file,
                                 function=name, file=product_path(file, packages), reason=reason))
    return found


def hidden_findings(report):
    """Code a macro of the product wrote inside a function the generator mutated (R002 F1): the
    mutants never touch it, so a backdoor there is invisible. Macros of the toolchain's headers
    (`NULL`, `bool`, `INT32_MAX`) are not reported by the generator. Not approvable."""
    found = []
    for source in report.sources:
        for function, macro, line, defined_in in source.hidden:
            found.append(finding("macro-hidden-code", module=report.label, file=source.file, line=line,
                                 function=function, macro=macro, defined_in=defined_in))
    return found


def function_findings(report, verdicts):
    """Every function with mutants needs a mutant that some test killed by a failed check. A
    duplicate counts with the verdict of the mutant it duplicates (the same object, the same run)."""
    by_id = {v.mutant.id: v.verdict for v in verdicts}
    by_function = {}
    for verdict in verdicts:
        key = (verdict.mutant.file, verdict.mutant.function)
        by_function.setdefault(key, set()).add(by_id[verdict.of] if verdict.of else verdict.verdict)
    found = []
    for (file, function), kinds in sorted(by_function.items()):
        if "killed-assert" in kinds or "killed-perf" in kinds or "survived" in kinds or "unrun" in kinds:
            continue  # survivors and unrun mutants are findings of their own
        rule = "crash-only-function" if "killed-crash" in kinds else "no-assert-kill-function"
        found.append(finding(rule, module=report.label, file=file, function=function))
    return found


def crash_ratio_findings(report, verdicts):
    """B31: a function whose kills are mostly crashes, not failed checks. Counts follow `function_findings`
    (a duplicate counts with the verdict of its original). Only functions with a check kill are judged here."""
    by_id = {v.mutant.id: v.verdict for v in verdicts}
    counts = {}
    for verdict in verdicts:
        kind = by_id[verdict.of] if verdict.of else verdict.verdict
        if kind in ("killed-assert", "killed-crash"):
            pair = counts.setdefault((verdict.mutant.file, verdict.mutant.function), [0, 0])
            pair[kind == "killed-crash"] += 1
    found = []
    for (file, function), (asserts, crashes) in sorted(counts.items()):
        kills = asserts + crashes
        if asserts and kills >= MIN_KILLS and crashes * CRASH_RATIO_DEN > kills * CRASH_RATIO_NUM:
            found.append(finding("crash-kill-ratio", module=report.label, file=file, function=function,
                                 asserts=asserts, crashes=crashes, ratio="%.3f" % (crashes / kills),
                                 threshold="%d/%d" % (CRASH_RATIO_NUM, CRASH_RATIO_DEN), min_kills=MIN_KILLS))
    return found


def survivor_findings(report, verdicts, approval_set, used, approval_kind=approvals.KIND_EQUIVALENT_MUTANT):
    """`approval_kind` is the kind that covers a survivor, or a tuple of kinds tried in order (`run`, `extra_kinds`)."""
    kinds = (approval_kind,) if isinstance(approval_kind, str) else tuple(approval_kind)
    found = []
    for verdict in verdicts:
        if verdict.verdict != "survived":
            continue
        fields = survivor_fields(report.label, verdict.mutant)
        approval = next((a for a in (approval_set.covering(kind, verdict.mutant.id) for kind in kinds)
                         if a is not None), None)
        if approval is None:
            found.append(finding("survived-mutant", **fields))
        else:
            used.add(approval.stem)
    return found


def module_summary(report, verdicts, perf=None):
    verdict_counts = {name: 0 for name in mutants_verdict.VERDICTS}
    operators = {}
    for verdict in verdicts:
        verdict_counts[verdict.verdict] += 1
        operators[verdict.mutant.operator] = operators.get(verdict.mutant.operator, 0) + 1
    survivors = [{"id": v.mutant.id, "at": "%s:%d" % (v.mutant.file, v.mutant.line),
                  "operator": v.mutant.operator, "replacement": v.mutant.replacement}
                 for v in verdicts if v.verdict == "survived"]
    summary = {"total": len(verdicts), "verdicts": verdict_counts, "operators": operators,
               "survivors": survivors, "tce": mutants_verdict.tce_counts(report, verdicts)}
    if perf is not None:
        summary["perf"] = perf
    return summary


def module_findings(report, approval_set, used, approval_kind=approvals.KIND_EQUIVALENT_MUTANT, packages=None,
                    perf=None, *, product_cell):
    """(findings, summary) for one report. `perf` is `(classes, evidence)` of the module (T090) or None; `product_cell`
    the cell the module was built in (`outside_product`)."""
    found, baseline_ids = mutants_verdict.baseline_findings(report)
    verdicts, problems = mutants_verdict.derive(report, baseline_ids)
    found.extend(problems)
    perf_summary = None
    if perf is not None:
        verdicts, perf_found, perf_summary = mutants_perf.apply(report, verdicts, perf[1], perf[0])
        found.extend(perf_found)
    found.extend(blindness_findings(report, verdicts))
    found.extend(unviable_findings(report, verdicts))
    found.extend(skipped_findings(report, product_cell, packages))
    found.extend(hidden_findings(report))
    found.extend(survivor_findings(report, verdicts, approval_set, used, approval_kind))
    found.extend(function_findings(report, verdicts))
    found.extend(crash_ratio_findings(report, verdicts))
    return found, module_summary(report, verdicts, perf_summary)


def run(args, approval_kind=approvals.KIND_EQUIVALENT_MUTANT, extra_kinds=None):
    """`extra_kinds` maps a report label to further approval kinds accepted for that module's survivors, after
    `approval_kind` (`mutants-witness`: a witness module that is the head's code, docs/witness.md). Every other
    module is covered by `approval_kind` alone."""
    reports = mutants_report.load_reports_dir(args.results)
    listed = load_policy(args.policy)
    approval_set = approval_args.load_from_args(args)
    classes = load_perf_classes(args.policy)
    evidence = mutants_perf.load_dir(getattr(args, "perf_results", None))
    return judge_reports(reports, listed, classes, approval_set, evidence, args.product_cell, approval_kind, extra_kinds)


def judge_reports(reports, listed, classes, approval_set, evidence, product_cell,
                  approval_kind=approvals.KIND_EQUIVALENT_MUTANT, extra_kinds=None):
    """The verdict over loaded reports: `listed` and `classes` are the policy's modules and perf classes, `evidence`
    the perf evidence (mutants_perf.load_dir)."""
    extra_kinds = extra_kinds or {}
    used = set()
    found = list(approval_set.problems)
    summaries = {}
    packages = product_packages(listed)
    for label in sorted(reports):
        if label not in listed:
            found.append(finding("module-not-in-policy", module=label))
            continue
        perf = (classes[label], evidence.get(label, {})) if label in classes else None
        kinds = (approval_kind,) + tuple(extra_kinds.get(label, ()))
        module, summaries[label] = module_findings(reports[label], approval_set, used, kinds, packages, perf,
                                                   product_cell=product_cell)
        found.extend(module)
    for label in sorted(set(listed) - set(reports)):
        found.append(finding("policy-module-without-report", module=label))
    by_kind = {}
    for approval in approval_set.valid:
        if approval.stem in used:
            by_kind.setdefault(approval.kind, []).append(approval.stem)
    return GateResult(GATE_ID, found, {"modules": summaries, "approvals_used": sorted(used),
                                       "approvals_used_by_kind": {kind: sorted(by_kind[kind]) for kind in sorted(by_kind)}})


def policy_of_text(text, where="policy"):
    """(module labels, {module: perf classes}) of a policy's text (`load_policy`, `load_perf_classes`)."""
    document = _policy_document(text, where)
    return sorted(document["module"]), {label: classes for label, table in document["module"].items()
                                        for classes in [perf_classes(label, table)] if classes}


def add_parser(subparsers):
    parser = subparsers.add_parser("mutants", allow_abbrev=False,
                                   help="zero surviving mutants in every mutated module")
    parser.add_argument("--results", required=True)
    parser.add_argument("--policy", required=True)
    parser.add_argument("--perf-results")
    parser.add_argument("--product-cell", default=DEFAULT_PRODUCT_CELL,
                        help="the cell the modules were built in, as the output tree names it (default %(default)s: the "
                             "project's root cell; `rigor grade` passes its tree's product cell, #361)")
    parser.add_argument("--out")
    approval_args.add_approval_arguments(parser, repo_and_head_optional=True)
    parser.set_defaults(handler=gate_handler(run), gate_id=GATE_ID)
