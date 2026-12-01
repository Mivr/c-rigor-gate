"""The `mutants` step of `rigor grade`: mutation testing of every product library with product sources.

Everything that decides what is mutated and against which tests is gate-owned:
  * mutation applies to a module by the facts of the build graph, never by a declared level (#31): every
    `c_library` of the product whose `mutsrc` lists sources (`mutated`). A binary has no mutant runner, and a
    library whose code the gate generates (`c_catalog`, `c_embed`, `c_enum`) or that has only headers has no source
    to mutate. A library or binary of the product that `products/<p>/policy.toml` does not list is
    `module-not-in-policy`, and a grading that would mutate nothing fails;
  * the tests of a module are the product `c_test`s of the module's own package that list the module directly
    in their `deps` (`own_tests`), found with `buck2 uquery` in the grading tree, never declared by the product.
    A test of another package never runs against the module's mutants, so neither it nor a library only it
    links is an input of the module's mutant runs;
  * the `c_mutants` targets live in a generated package (`gate-mutants/BUCK`, one gate macro call per
    module) of the scaffold cell (#362, `grade_packages`: `grade/<cell>/gate-mutants/`), never in the product's
    directory. Every product target is visible to the generated packages of its own cell's grade.
The reports are built in release mode (cached like any build; `--uncached` applies) and judged by
`mutants_judge` (#359: the layout this step read is its plan; `rigor mutants`' own code judges the reports) in
process. NOT_RUN unless the tree built and every test passed.
In role test-author it is PASS with info `not-applicable`: the head is the stub commit (P002 Q2).
"""

import os
import re
from concurrent.futures import ThreadPoolExecutor
from dataclasses import replace

from rigor_lib import approvals, cells, grade_build, grade_context, grade_decoupling, grade_judge, grade_packages, grade_policy
from rigor_lib import grade_tier, jsonio, judge_io, mutants_judge, mutants_plan, role_judge
from rigor_lib import mutants_gate as rigor_mutants
from rigor_lib import perf_package, perf_policy
from rigor_lib.errors import InternalError
from rigor_lib.findings import finding
from rigor_lib.mutants_plan import PACKAGE_DIR, PERF_KIT, Layout, Module, Plan, _link_deps, direct_tests, mutated  # noqa: F401
from rigor_lib.mutants_plan import build_file_text, own_tests, perf_binary, plan, policy_text, target_label, target_name  # noqa: F401

REQUIRED = ("assemble", "buckfiles", "build", "tests-release", "tests-san")
PLATFORM = "toolchains//:linux_release"
_ROOT = cells.DISPLAY + "//"
_LABEL = re.compile(r"[A-Za-z0-9_.-]+//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+")
_TAIL_CHARS = 4000
# Modules per `buck2 build` (T115). 112 modules in one build (42k actions) died three times of 3 with an h2
# BrokenPipe under the shared 8 GiB cgroup. 12 keeps a build near 4k actions (about ten builds for 112 modules):
# small enough for the stream and the daemon to survive, large enough that the RE farm still sees a wide graph.
MUTANTS_CHUNK = 12
# Chunk builds in flight at once in the one daemon (T121). Sequential chunks left the RE farm (64 slots) mostly idle:
# each chunk waited for its slowest module. 3 x 12 modules is about 12k actions in the daemon at a time, a
# third of the 42k-action build that died (T115) and three times the 4k of one chunk; the memory the daemon holds
# grows with the graph in flight, so this is the knob to lower if a grade dies of a dropped stream again.
MUTANTS_INFLIGHT = 3
PERF_DIR = "mutants-perf"


def _short(label):
    """`root//pkg:name` -> `//pkg:name`; a label of another cell keeps its cell (`gate//pkg:name`)."""
    if not isinstance(label, str) or not _LABEL.fullmatch(label):
        raise InternalError("odd target label from buck2: %r" % (label,))
    return label[len(cells.DISPLAY):] if label.startswith(_ROOT) else label


def _direct_deps(label, entry, keys=("deps",)):
    out = []
    for key in keys:
        deps = entry.get(key, [])
        if not isinstance(deps, list) or not all(isinstance(d, str) for d in deps):
            raise InternalError("%s: odd %s from buck2" % (label, key))
        out.extend(_short(d) for d in deps)
    return tuple(out)


def parse_layout(result_targets, attributes, binaries):
    """Layout from the three queries: `ctest_results` targets (attribute `test`), the attributes of every
    library, test, binary and `mutsrc` of the product and the libraries they reach in other cells (a library `x`
    of the product is a `c_library` iff `x_mutsrc` exists), and the labels of the `cxx_binary` targets."""
    if not isinstance(result_targets, dict) or not isinstance(attributes, dict):
        raise InternalError("odd query output from buck2")
    tests = set()
    for entry in result_targets.values():
        if not isinstance(entry, dict):
            raise InternalError("odd ctest_results from buck2")
        tests.add(_short(entry.get("test")))
    entries = {_short(label): entry for label, entry in attributes.items()}
    if not all(isinstance(entry, dict) for entry in entries.values()):
        raise InternalError("odd attributes from buck2")
    ours = {label for label in entries if label.startswith("//")}
    libs = {label for label in ours if label + "_mutsrc" in entries}
    external = {label for label in entries if not label.startswith("//")}
    binary_labels = {_short(label) for label in binaries}
    missing = (tests | binary_labels) - set(entries)
    if missing:
        raise InternalError("no attributes for %s" % sorted(missing))
    labels = sorted(libs | tests | binary_labels | external)
    links = {label: _direct_deps(label, entries[label], _DEP_KEYS) for label in labels}
    deps = {label: tuple(d for d in links[label] if d.startswith("//")) for label in labels if label.startswith("//")}
    sourceless = {label for label in libs if entries[label + "_mutsrc"].get("srcs") == []}
    return Layout(frozenset(libs), frozenset(binary_labels), frozenset(tests), deps, frozenset(external), links,
                  sourceless=frozenset(sourceless))


_EXTERNAL_KINDS = "^(cxx_library|prebuilt_cxx_library)$"
_DEP_KEYS = ("deps", "exported_deps")


def add_external(attributes, query):
    """Add to ATTRIBUTES (label -> attributes, as the queries print them) the libraries of other cells that
    the product reaches through `deps` and `exported_deps`, closed under the same two attributes. `query(labels)`
    returns the attributes of those labels that are libraries. (`deps(//...)` cannot do this in the unconfigured
    graph: it also follows the toolchain's hidden deps.) A dep that is not a library stays out and is reported
    by `plan` as `unresolved-link-dep`."""
    seen = set(attributes)
    pending = set()

    def note(entry):
        for key in _DEP_KEYS:
            deps = entry.get(key, []) if isinstance(entry, dict) else []
            if isinstance(deps, list):
                pending.update(d for d in deps if isinstance(d, str) and not d.startswith(_ROOT))
    for entry in list(attributes.values()):
        note(entry)
    while pending - seen:
        asked = sorted(pending - seen)
        seen.update(asked)
        found = query(asked)
        if not isinstance(found, dict):
            raise InternalError("odd query output from buck2")
        for label, entry in found.items():
            attributes[label] = entry
            note(entry)
    return attributes


_ATTRIBUTE = ["--output-format", "json", "--output-attribute"]


def _query(tree, args, flags=()):
    code, out, err = grade_build.run_buck(tree, ["uquery"] + args + list(flags))
    if code != 0:
        raise InternalError("buck2 uquery failed: %s" % err.strip()[-500:])
    return grade_packages.shown(out, tree)


def query_libraries(tree, labels, flags=()):
    """The attributes `deps` and `exported_deps` of those of `labels` that are libraries (`add_external`'s question)."""
    expression = "kind('%s', set(%s))" % (_EXTERNAL_KINDS, " ".join(labels))
    return jsonio.strict_loads(_query(tree, [expression] + _ATTRIBUTE + ["^(deps|exported_deps)$"], flags).encode("utf-8"))


def read_layout(run, graph=None):
    """The Layout of the product in `run.tree`, and of the `c_perf` binaries of the grade's `gate-perf` package while it
    exists (`read_plan` writes it), named as results name them (`//gate-perf:x`, `grade_packages.shown`), as when the
    package lay in the product's directory. The graph engine (#364, `graph`) answers the same queries from its stage Q
    (graph_later.Later.layout)."""
    if graph is not None:
        return graph.layout(run.tree)

    def query(args):
        return _query(run.tree, args)
    attribute = _ATTRIBUTE
    perf = grade_packages.exists(run.tree, perf_policy.PACKAGE)
    product = "//..." + (" + " + grade_packages.label("//%s/..." % perf_policy.PACKAGE, run.tree) if perf else "")
    results = jsonio.strict_loads(query(["kind(ctest_results, //...)"] + attribute + ["^test$"]).encode("utf-8"))
    attributes = jsonio.strict_loads(query(
        ["kind('^(cxx_library|cxx_binary|cxx_test|mutsrc)$', %s)" % product] + attribute + ["^(deps|exported_deps|srcs)$"]).encode("utf-8"))
    binaries = [line.strip() for line in query(["kind(cxx_binary, %s)" % product]).splitlines() if line.strip()]
    fuzz = jsonio.strict_loads(query(["kind(fuzz_run, //...)"] + attribute + ["^binary$"]).encode("utf-8"))
    sim = jsonio.strict_loads(query(["kind(sim_run, //...)"] + attribute + ["^binary$"]).encode("utf-8"))
    return layout_from(results, attributes, binaries, fuzz, sim, lambda labels: query_libraries(run.tree, labels))


def layout_from(results, attributes, binaries, fuzz, sim, libraries):
    """The Layout from the answers of `read_layout`'s queries; `libraries(labels)` answers `query_libraries`."""
    # The libFuzzer binary behind a `c_fuzz` (`<name>__bin`) is the fuzz target's, not a module: no mutants.
    if not isinstance(fuzz, dict) or not all(isinstance(entry, dict) for entry in fuzz.values()):
        raise InternalError("odd query output from buck2")
    behind_fuzz = {entry.get("binary") for entry in fuzz.values()}
    # Likewise the binary behind a `c_sim` (`<name>__bin`, T2G1): the world is graded through its facts, not mutated as a module.
    if not isinstance(sim, dict) or not all(isinstance(entry, dict) for entry in sim.values()):
        raise InternalError("odd query output from buck2")
    behind_fuzz |= {entry.get("binary") for entry in sim.values()}
    binaries = [label for label in binaries if label not in behind_fuzz]
    if not isinstance(attributes, dict):
        raise InternalError("odd query output from buck2")
    return parse_layout(results, add_external(attributes, libraries), binaries)


def write_package(run, modules, graph=None):
    """Write the `c_mutants` package of the tree (`grade_packages`). Returns the sha256 of its BUCK file. The graph engine
    (`graph`) wrote it before the build that built it (graph_later)."""
    if graph is not None:
        return graph.mutants_package(run, modules)
    return write_package_files(run.tree, modules)


def write_package_files(tree, modules):
    files = grade_packages.write(tree, PACKAGE_DIR, [(grade_packages.BUILD_FILE, build_file_text(modules).encode("utf-8"))])
    return files[grade_packages.BUILD_FILE]


def chunks_of(count):
    """The index ranges `build_reports` builds one by one: `MUTANTS_CHUNK` modules each, the last one shorter."""
    return [range(start, min(start + MUTANTS_CHUNK, count)) for start in range(0, count, MUTANTS_CHUNK)]


def _build_chunk(run, flags, number, indexes, labels, perf_labels):
    """One bounded `buck2 build` of the chunk's targets (and `[perf]` outputs), retried once when it died of a
    transport failure. Returns (results, exit code, stderr, executed, cached, retried). Safe to run in several
    threads at once: every file it writes is named after the chunk, and its action counts come from the build's
    own event log, not from "the last command"."""
    report = run.report_path("mutants-%03d" % number)
    events = run.report_path("mutants-%03d" % number).replace(".json", ".events.pb.zst")
    wanted = [grade_packages.label(labels[i], run.tree) for i in indexes]
    extra = sorted(grade_packages.label(perf_labels[i], run.tree) for i in indexes if i in perf_labels)
    executed = cached = 0
    retried = False
    while True:
        for path in (report, events):
            if os.path.lexists(path):
                os.unlink(path)  # never read a report an earlier run (or attempt) left
        code, _, err = grade_build.run_buck(run.tree, ["build", "--target-platforms", PLATFORM, "--keep-going",
                                                     "--build-report", report, "--event-log", events] + flags + wanted + extra)
        done_executed, done_cached = grade_build.action_counts(run.tree, events)
        executed, cached = executed + done_executed, cached + done_cached
        results = grade_build.read_report(report, run.tree) or {}
        missing = any((results.get(label) or {}).get("success") != "SUCCESS" for label in wanted)
        if retried or not (code != 0 and missing and grade_build.transport_failure(err)):
            return results, code, err, executed, cached, retried
        retried = True   # the same daemon: its cache is warm, so the retry only redoes what was not finished


def _build_chunks(run, flags, labels, perf_labels, uncached):
    """Build every chunk, at most `inflight(uncached)` at a time in the one daemon; the outcomes in chunk order.
    A chunk that raises (Buck2 could not run, a timeout) stops the ones not started yet and re-raises once the
    running ones are done, as the sequential loop stopped at it."""
    ranges = chunks_of(len(labels))
    workers = max(1, min(inflight(uncached), len(ranges)))
    with ThreadPoolExecutor(max_workers=workers) as pool:
        futures = [pool.submit(_build_chunk, run, flags, n, r, labels, perf_labels) for n, r in enumerate(ranges)]
        try:
            return [f.result() for f in futures]
        except BaseException:
            for f in futures:
                f.cancel()
            raise


def inflight(uncached):
    """Chunk builds running at once. The first uncached build in a daemon that has not verified the toolchain
    primes it first (`grade_build.run_buck`, whose check reads "the last command"): uncached chunks stay one at a
    time, so that priming never runs beside another build."""
    return 1 if uncached else MUTANTS_INFLIGHT


def build_reports(run, uncached, modules, graph=None):
    """Build every c_mutants target in chunks of `MUTANTS_CHUNK` modules, `MUTANTS_INFLIGHT` chunks at a time in
    one daemon; copy the reports. Returns (findings, metadata, built indexes). One build of every module died of
    a dropped stream and took every pending target with it (T115); a chunk that dies that way is retried once,
    and a chunk that still fails costs only its own modules. Sequential chunks left the farm idle while the
    slowest module of each one finished (T121); the chunks overlap now. The outcome never depends on the order
    in which they finish: results, findings and metadata are assembled in chunk order. In the graph engine (`graph`)
    each chunk is a request of the build that built them (graph_later.Later.mutants_outcomes)."""
    labels = [target_label(m) for m in modules]
    perf_labels = {i: target_label(m) + "[perf]" for i, m in enumerate(modules) if m.perf}
    flags = ["--no-remote-cache"] if uncached else []
    out_dir = run.mutants_reports
    os.makedirs(out_dir)
    metadata = {"executed_actions": 0, "cached_actions": 0, "exit_code": 0, "chunks": 0, "retried": []}
    found, built = [], []
    outcomes = _build_chunks(run, flags, labels, perf_labels, uncached) if graph is None else \
        graph.mutants_outcomes(run, modules)
    for number, (indexes, outcome) in enumerate(zip(chunks_of(len(modules)), outcomes)):
        results, code, err, executed, cached, retried = outcome
        metadata["chunks"] += 1
        metadata["executed_actions"] += executed
        metadata["cached_actions"] += cached
        if retried:
            metadata["retried"].append(number)
        if code != 0:
            if metadata["exit_code"] == 0:
                metadata["exit_code"] = code
            metadata["stderr_tail"] = err[-_TAIL_CHARS:]
        for index in indexes:
            entry = results.get(grade_packages.label(labels[index], run.tree))
            source = None
            if entry is not None and entry.get("success") == "SUCCESS":
                source = grade_build.output_path(run.tree, labels[index], entry)
            if source is None:
                found.append(finding("mutants-build-failed", module=modules[index].label))
                continue
            with open(os.path.join(out_dir, "%03d.json" % index), "xb") as handle:
                handle.write(jsonio.read_bytes(source))
            built.append(index)
        found.extend(_copy_perf(run, results, {i: perf_labels[i] for i in indexes if i in perf_labels}, built, modules))
    return found, metadata, built


def _copy_perf(run, results, perf_labels, built, modules):
    """Copy the perf evidence of the modules that have it into `<work>/mutants-perf/` (beside the reports)."""
    if not perf_labels:
        return []
    out_dir = os.path.join(os.path.dirname(run.mutants_reports), PERF_DIR)
    os.makedirs(out_dir, exist_ok=True)
    found = []
    for index, label in sorted(perf_labels.items()):
        entry = results.get(grade_packages.label(label.split("[")[0], run.tree))   # the sub-target's output is under the target
        source = None
        if entry is not None and entry.get("success") == "SUCCESS":
            source = grade_build.output_path(run.tree, label, {"outputs": {"DEFAULT": entry.get("outputs", {}).get("perf", [])}})
        if source is None:
            found.append(finding("perf-build-failed", module=modules[index].label))
            continue
        with open(os.path.join(out_dir, "%03d.json" % index), "xb") as handle:
            handle.write(jsonio.read_bytes(source))
    return found


def judge(g, run, modules, built, approval_kind=approvals.KIND_EQUIVALENT_MUTANT, renames=None, extra_kinds=None,
          used_by_kind=None):
    """`rigor mutants` over the reports of the modules that built (mutants_judge.judge_modules), for a caller outside
    the grade's gates (`lane_mutants`). Returns (findings, per-module summaries, approvals used), all in terms of the
    product's labels; `used_by_kind`, a dict, receives {kind: [approvals used]}."""
    manifest = judge_io.Manifest(rigor_mutants.GATE_ID, {
        "reports": run.mutants_reports, "approvals": g.approvals_resolved, "perf_results": perf_results(run)})
    plan = {"built": built, "product_cell": grade_context.tree_cell(run.tree)}
    found, summaries, used, by_kind = mutants_judge.judge_modules(manifest, plan, modules, approval_kind, renames,
                                                                  extra_kinds)
    if used_by_kind is not None:
        used_by_kind.update(by_kind)
    return found, summaries, used


def perf_results(run):
    """Where `build_reports` copies the perf evidence of a tree (beside the reports)."""
    return os.path.join(os.path.dirname(run.mutants_reports), PERF_DIR)


def perf_failed(found, modules):
    """The indexes of `modules` whose perf evidence did not build, from the findings of `build_reports`."""
    failed = {item["module"] for item in found if item["rule"] == "perf-build-failed"}
    return [index for index, module in enumerate(modules) if module.label in failed]


def plan_document(g, run, layout, modules, built, found):
    """The plan mutants_judge reads: the layout, the tier, the modules built and what became of them."""
    return {"layout": mutants_plan.layout_document(layout), "tier": grade_tier.metadata(g),
            "product_cell": grade_context.tree_cell(run.tree) if built else None,
            "modules": [m.label for m in modules], "chunks": [list(chunk) for chunk in chunks_of(len(modules))],
            "built": list(built), "perf_failed": perf_failed(found, modules)}


def judge_inputs(g, run, gate, document, head=None):
    """The roles of mutants_judge for `gate`."""
    return {"task": g.args.task, "policy": grade_policy.policy_path(g), "perf": grade_judge.perf_snapshot(g),
            "plan": grade_judge.write_plan(g, gate, "plan", document), "reports": run.mutants_reports,
            "perf_results": perf_results(run), "approvals": g.approvals_resolved, "head": head}


def mutants_gate(g):
    if any(g.status.get(gate) != "PASS" for gate in REQUIRED):
        return None  # no clean build and green tests: nothing to judge
    if role_judge.is_test_author(g.args.task):
        # The head is the stub commit (mutants_judge): not applicable.
        return grade_judge.run(g, mutants_judge, grade_judge.only(
            mutants_judge, task=g.args.task, policy=grade_policy.policy_path(g)), gate=rigor_mutants.GATE_ID)
    return _run(g, grade_build.TreeRun(g.tree, g.work, mutants_reports=os.path.join(g.work, "mutants-reports")))


def read_graded_layout(g, run):
    """`read_layout` plus the product's integration and simulation tests (`grade_decoupling.apart_tests`): the
    layout every mutant selection of a grade starts from."""
    layout = read_layout(run, getattr(g, "graph", None))
    return replace(layout, apart=grade_decoupling.apart_tests(g, layout.tests))


def read_plan(g, run):
    """(layout, Plan) of the product in `run.tree`: what the grade measures, and what the lane command
    (`lane_mutants`) measures for the modules it is asked about, comes from this one function."""
    listed = grade_policy.load_modules(grade_policy.policy_path(g))
    targets = perf_policy.load(grade_policy.policy_path(g), getattr(g, "perf", None))
    graph = getattr(g, "graph", None)
    if targets and graph is not None:   # the graph engine wrote it before stage Q
        graph.perf_write(run.tree, targets)
    elif targets:   # the perf binaries must be in the tree before the layout is read
        perf_package.write(run.tree, targets)
    layout = read_graded_layout(g, run)
    return layout, plan(layout, listed, perf_policy.by_module(targets))


def build_plan(g, run):
    """The Plan of the product in `run.tree` (`read_plan`)."""
    return read_plan(g, run)[1]


def _run(g, run):
    layout, chosen = read_plan(g, run)
    modules, built, found, driver = chosen.modules, [], [], {}
    graph = getattr(g, "graph", None)
    if modules:
        driver["package_sha256"] = write_package(run, modules, graph)
        found, build_metadata, built = build_reports(run, g.args.uncached, modules, graph)
        driver.update(build_metadata)
    document = plan_document(g, run, layout, modules, built, found)
    return grade_judge.run(g, mutants_judge, judge_inputs(g, run, rigor_mutants.GATE_ID, document), driver,
                           gate=rigor_mutants.GATE_ID)
