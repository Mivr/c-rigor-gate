"""The planner of the graph engine (#364): what the gates up to `tests-stub` build in stage E1, and what each judges in
stage J1.

`Plan.request` turns the layout of stage Q into E1's builds (graph_evidence.Request), one per build the in-process
planner of a gate would run (`grade_checks`, `grade_build`, `grade_structure`, `grade_sanmodes`), with the same labels in
the same mode. `Plan.collect` then does, from E1's answers, what those planners do after their builds: it copies the same
evidence to the same files under `--work` (`facts/`, `libc.symbols`, `test-results/<mode>/`, `structure-facts/`,
`modes-*/`), sets what later gates read on the grading (`facts`, `built`), writes the same plan files under
`<work>/judges/`, and records each gate's judgement (`Judging`: the judge module, its roles with the same paths, the
driver's metadata) or the exception its planner would have raised.

Everything here is speculative: it does not know the status of a gate before J1 has judged it, so it plans every gate the
grade selects whose evidence can exist (a `structure` that will be NOT_RUN because `build` fails is still planned).
`graph_engine` decides at each gate's turn, from the statuses of the gates before it, exactly as the in-process step does,
whether the gate runs; a gate that does not run discards its judgement, and an exception is raised only at the turn of a
gate that runs (the in-process planner raised it there).
"""

import os
import shutil
from dataclasses import dataclass, field

from rigor_lib import applicability, applicability_judge, buckfiles_judge, build_judge, contract_judge
from rigor_lib import decoupling_config, decoupling_judge, facts_third_party, grade_build, grade_checks, grade_context
from rigor_lib import grade_decoupling, grade_judge, grade_packages, grade_policy, grade_sanmodes, grade_steps
from rigor_lib import grade_structure, graph_evidence, graph_judges, graph_layout, layering, layering_judge, modes_compare
from rigor_lib import modes_judge
from rigor_lib import sanitizer_tests_judge, semantic_judge, structure, structure_judge, suppressions_judge, symbols_judge
from rigor_lib import tests_judge, tests_stub_judge
from rigor_lib.errors import InternalError

RELEASE = graph_evidence.RELEASE
ANDROID = "android_release"
SANITIZER_MODES = grade_sanmodes.SANITIZER_MODES
MODE_PLATFORMS = {"san": "linux_san", "msan": "linux_msan", "tsan": "linux_tsan"}
BEFORE_STRUCTURE = ("facts", "facts-android", "build-release", "build-san")   # E1's first build (`phases`)
SECOND = ("structure", "mode-divergence", "applicability", "tests-msan", "tests-tsan")   # judged after E1's second build
FACT_USERS = ("semantic-suppressions", "symbols", "layering", "decoupling", "applicability")
_TAIL_CHARS = 4000
_REASON_CHARS = 500


@dataclass
class Judging:
    """One gate's judgement as the in-process step would ask for it: `grade_judge.run(g, module, roles, driver, gate)`."""
    gate: str
    module: object
    roles: dict
    driver: dict = None
    outputs: tuple = ()
    after: dict = None    # {role: gate}: the role is that gate's judgement, laid out by the action (rigor_judge `after`)


@dataclass
class Plan:
    """The plan of one grading (module docstring)."""
    g: object
    layout: object                                  # graph_layout.Layout, or None when nothing can be built
    requests: dict = field(default_factory=dict)    # name -> graph_evidence.Request
    judgings: dict = field(default_factory=dict)    # gate -> Judging
    errors: dict = field(default_factory=dict)      # gate -> the exception its planner raised
    notes: dict = field(default_factory=dict)       # what `request` learned for `collect`

    def selected(self, gate):
        chosen = getattr(self.g, "selected", None)
        return chosen is None or gate in chosen

    def deferred(self, gate, function, *args):
        """`function(*args)`, or None with the exception kept for `gate`'s turn."""
        try:
            return function(*args)
        except Exception as exc:  # the in-process planner raised it inside the gate's step
            self.errors.setdefault(gate, exc)
            return None

    def request(self):
        """E1's builds, from the layout."""
        if self.layout is None:
            return
        if any(self.selected(gate) for gate in FACT_USERS):
            self.deferred("facts", self._request_facts)
        if self.selected("build"):
            self.deferred("build", self._request_build)
        if self.selected("structure"):
            self.deferred("structure", self._request_structure)
        if self.selected("mode-divergence"):
            self.deferred("mode-divergence", self._request_modes)
        for mode in SANITIZER_MODES:
            if self.selected("tests-" + mode):
                self.deferred("tests-" + mode, self._request_sanitizer, mode)

    def phases(self):
        """E1's two builds (graph_evidence.Builds): the requests of `facts` and `build`, then the others."""
        before = [r for name, r in sorted(self.requests.items()) if name in BEFORE_STRUCTURE]
        return before, [r for name, r in sorted(self.requests.items()) if name not in BEFORE_STRUCTURE]

    def write_structure(self):
        """`gate-structure`, written between E1's builds as `structure` writes it after `build` (graph_evidence)."""
        modules, _, labels = self.notes.get("structure", (None, None, None))
        if labels is None:
            return
        try:
            grade_structure.write_package(self.g.tree, modules)
        except Exception as exc:  # the in-process planner raised it inside the gate's step
            self.errors.setdefault("structure", exc)
            del self.notes["structure"]
            for name in ("structure", "structure-android"):
                self.requests.pop(name, None)

    def collect(self, stage):
        """After E1 (`stage`, graph_evidence.Builds): the evidence copied, the grading's state set, every judgement."""
        self.collect_first(stage)
        self.collect_second(stage)

    def collect_first(self, stage):
        """After E1's first build: the evidence of `facts` and `build` copied, the grading's state set, and the
        judgements that need no more evidence (every gate up to `tests-stub` but those of `SECOND`)."""
        g = self.g
        if self.layout is not None:
            if "facts" in self.notes:
                g.facts = self._collect_facts(stage)
                if isinstance(g.facts, str):
                    print("facts          not built: %s" % g.facts)
            if "build" in self.notes:
                self.deferred("build", self._collect_build, stage)
        self._judge_checks()
        self._judge_tests()

    def collect_second(self, stage):
        """After E1's second build: the evidence of `SECOND`'s gates copied and their judgements."""
        if self.layout is not None:
            for gate, collect in (("structure", self._collect_structure), ("mode-divergence", self._collect_modes)):
                if gate in self.notes:
                    self.deferred(gate, collect, stage)
        if self.selected("applicability") and isinstance(self.g.facts, grade_checks.FactsBuild) \
                and "structure-modules" in self.notes:
            self.deferred("applicability", self._judge_applicability, self.g.facts)
        self._judge_sanitizers(stage)

    # -------------------------------------------------------------------------------------------- facts

    def _request_facts(self):
        if self.layout.error is not None:
            self.notes["facts"] = "query failed: %s" % self.layout.error.strip()[-_REASON_CHARS:]
            return
        labels = self.layout.labels(graph_layout.FACTS)
        labels += sorted(label + "_symbols" for label in facts_third_party.load().trusted)
        labels += [grade_checks.CTEST_FACTS]
        self.requests["facts"] = graph_evidence.Request(RELEASE, tuple(labels + [grade_checks.LIBC_TARGET]))
        android = self.layout.labels(graph_layout.ANDROID_FACTS)
        shared = self.layout.labels(graph_layout.ANDROID_SO)
        checks = self.layout.labels(graph_layout.APK_CHECK)
        missing = [label for label in shared if label + "_facts" not in android]
        if android and not missing:
            self.requests["facts-android"] = graph_evidence.Request(
                ANDROID, tuple(android + shared + checks + [grade_checks.LIBC_ANDROID_TARGET]))
        self.notes["facts"] = (labels, android, missing)

    def _collect_facts(self, stage):
        """`grade_checks._build_facts`, from E1: a FactsBuild, or why not (a string)."""
        if isinstance(self.notes["facts"], str):
            return self.notes["facts"]
        g = self.g
        labels, android, missing = self.notes["facts"]
        answer = stage.answer(self.requests["facts"])
        if answer.exit_code != 0 or not answer.results:
            return "build failed: %s" % answer.stderr.strip()[-_REASON_CHARS:]
        found, bad = grade_checks._artifacts(g, labels + [grade_checks.LIBC_TARGET], answer.results)
        if bad:
            return "no output for %s" % ", ".join(bad)
        directory = os.path.join(g.work, "facts")
        grade_checks._copy_facts(found, labels, directory, 0)
        libc = os.path.join(g.work, "libc.symbols")
        shutil.copyfile(found[grade_checks.LIBC_TARGET], libc)
        metadata = {"facts_targets": len(labels), "executed_actions": answer.executed, "cached_actions": answer.cached}
        if missing:
            return "c_android_so without facts: %s" % ", ".join(missing)
        if not android:
            return grade_checks.FactsBuild(directory, libc, metadata)
        more = stage.answer(self.requests["facts-android"])
        if more.exit_code != 0 or not more.results:
            return "android build failed: %s" % more.stderr.strip()[-_REASON_CHARS:]
        found, bad = grade_checks._artifacts(g, android + [grade_checks.LIBC_ANDROID_TARGET], more.results)
        if bad:
            return "no output for %s" % ", ".join(bad)
        grade_checks._copy_facts(found, android, directory, len(labels))
        libc_android = os.path.join(g.work, "libc-android.symbols")
        shutil.copyfile(found[grade_checks.LIBC_ANDROID_TARGET], libc_android)
        metadata["android_facts_targets"] = len(android)
        metadata["executed_actions"] += more.executed
        metadata["cached_actions"] += more.cached
        return grade_checks.FactsBuild(directory, libc, metadata, libc_android)

    # -------------------------------------------------------------------------------------------- build

    def _request_build(self):
        if self.layout.error is not None:
            self.notes["build"] = None
            return
        labels = self.layout.labels(graph_layout.RESULTS)
        for label in labels:
            if not grade_build._LABEL.fullmatch(label):
                raise InternalError("odd target label from buck2: %r" % label)
        self.notes["build"] = labels
        if labels:
            for mode in grade_context.MODES:
                self.requests["build-" + mode] = graph_evidence.Request("linux_" + mode, tuple(labels))

    def _collect_build(self, stage):
        """`grade_build.plan_tree` of the head tree, from E1; sets `g.built` for every clean mode."""
        g = self.g
        labels = self.notes["build"]
        if labels is None:
            status, driver = {"query": "failed", "targets": [], "modes": {}}, {"stderr_tail": self.layout.error[-_TAIL_CHARS:]}
        else:
            status, driver = {"query": "ok", "targets": labels, "modes": {}}, {}
            for mode in grade_context.MODES if labels else ():
                answer = stage.answer(self.requests["build-" + mode])
                out_dir = os.path.join(g.test_results, mode)
                entry = {"exit_code": answer.exit_code,
                         "outcomes": grade_build.collect_outcomes_from(g.tree, labels, answer.results, out_dir)}
                driver[mode] = _counts(answer)
                if answer.exit_code != 0:
                    driver[mode]["stderr_tail"] = answer.stderr[-_TAIL_CHARS:]
                if build_judge.clean(mode, entry):
                    g.built[mode] = out_dir
                status["modes"][mode] = entry
            if labels:
                for counter in ("executed_actions", "cached_actions"):
                    driver[counter] = sum(driver[m][counter] for m in grade_context.MODES)
        path = grade_judge.write_plan(g, build_judge.GATE_ID, "status", status)
        self.judgings["build"] = Judging("build", build_judge, {"status": path}, driver)

    # -------------------------------------------------------------------------------------------- structure

    def _request_structure(self):
        g = self.g
        facts = self.layout.attributes(graph_layout.STRUCTURE_FACTS, graph_layout.STRUCTURE_ATTRIBUTES)
        mutsrc = self.layout.attributes(graph_layout.MUTSRC, graph_layout.HEADERS)
        modules, header_only, every = grade_structure.parse_all(facts, mutsrc)
        plan = {"every": sorted(every), "modules": [m.label for m in modules], "built": [],
                "header_only": grade_structure.header_only_plan(header_only)}
        self.notes["structure"] = (modules, plan, None)
        if not modules:
            return
        labels = [grade_packages.label(grade_structure.target_label(m), g.tree) for m in modules]
        linux = tuple(label for m, label in zip(modules, labels) if m.kind != grade_structure.ANDROID_KIND)
        android = tuple(label for m, label in zip(modules, labels) if m.kind == grade_structure.ANDROID_KIND)
        if linux:
            self.requests["structure"] = graph_evidence.Request(RELEASE, linux)
        if android:
            self.requests["structure-android"] = graph_evidence.Request(ANDROID, android)
        self.notes["structure"] = (modules, plan, labels)

    def _collect_structure(self, stage):
        """`grade_structure._plan_structure`, from E1."""
        g = self.g
        modules, plan, labels = self.notes["structure"]
        directory, metadata = None, None
        if modules:
            results, metadata = {}, {"executed_actions": 0, "cached_actions": 0, "exit_code": 0}
            if "structure" in self.requests:
                answer = stage.answer(self.requests["structure"])
                results, metadata = dict(answer.results), _build_metadata(answer)
            if "structure-android" in self.requests:
                answer = stage.answer(self.requests["structure-android"])
                extra = _build_metadata(answer)
                results = {**results, **answer.results}
                for key in ("executed_actions", "cached_actions"):
                    metadata[key] += extra[key]
                metadata["exit_code"] = metadata["exit_code"] or extra["exit_code"]
                if "stderr_tail" in extra:
                    metadata["stderr_tail"] = metadata.get("stderr_tail", "") + extra["stderr_tail"]
            directory = grade_structure.fresh_dir(g, "structure-facts")
            for index, label in enumerate(labels):
                source = grade_structure.output_of(g, results, label)
                if source is None:
                    continue
                grade_structure.copy_file(source, os.path.join(directory, "%03d.json" % index))
                plan["built"].append(modules[index].label)
        self.judgings["structure"] = Judging("structure", structure_judge, {
            "policy": grade_policy.policy_path(g), "plan": grade_judge.write_plan(g, structure.GATE_ID, "plan", plan),
            "tree": grade_context.product_dir(g.tree), "structure": directory}, metadata)
        self.notes["structure-modules"] = frozenset(m.label for m in modules)

    # -------------------------------------------------------------------------------------------- mode-divergence

    def _request_modes(self):
        release = self.layout.labels(graph_layout.FACTS)
        existing = {mode: self.layout.labels(rule) for mode, rule in grade_structure.MODE_RULES}
        plan = {"release": release, "existing": existing, "msan_blocked": [], "built": {}}
        twins = {}
        if release:
            blockers = grade_sanmodes.msan_blockers_from(
                self.layout.attributes(graph_layout.FACTS, graph_layout.BLOCKER_ATTRIBUTES))
            plan["msan_blocked"] = grade_structure.msan_blocked(release, blockers)
            twins = {mode: modes_judge.twins_of(release, mode, existing[mode], set(plan["msan_blocked"]))[0]
                     for mode, _ in grade_structure.MODE_RULES}
            self.requests["modes-release"] = graph_evidence.Request(RELEASE, _with_calls(release))
            for mode, wanted in twins.items():
                if wanted:
                    self.requests["modes-" + mode] = graph_evidence.Request(MODE_PLATFORMS[mode], _with_calls(wanted))
        self.notes["mode-divergence"] = (release, plan, twins)

    def _collect_modes(self, stage):
        """`grade_structure._modes`, from E1."""
        g = self.g
        release, plan, twins = self.notes["mode-divergence"]
        roles = {role: None for role in modes_judge.ROLES}
        driver = None
        if release:
            roles["release"] = grade_structure.fresh_dir(g, "modes-release")
            plan["built"]["release"], release_meta = _copy_mode(g, stage.answer(self.requests["modes-release"]),
                                                                release, roles["release"])
            driver = {"release": release_meta}
            for mode, _ in grade_structure.MODE_RULES:
                if not twins[mode]:
                    driver[mode] = {"executed_actions": 0, "cached_actions": 0, "exit_code": 0}
                    continue
                roles[mode] = grade_structure.fresh_dir(g, "modes-" + mode)
                plan["built"][mode], driver[mode] = _copy_mode(g, stage.answer(self.requests["modes-" + mode]),
                                                               twins[mode], roles[mode])
            for counter in ("executed_actions", "cached_actions"):
                driver[counter] = release_meta[counter] + sum(driver[mode][counter]
                                                              for mode, _ in grade_structure.MODE_RULES)
            complete = plan["built"]["release"] == release and all(
                plan["built"].get(mode, []) == twins[mode] for mode in twins)
            for mode, _ in grade_structure.MODE_RULES:
                if complete and twins[mode] and len(twins[mode]) != len(release):
                    roles["release_" + mode] = grade_structure._release_subset(g, roles["release"], release,
                                                                               twins[mode], mode)
        roles["plan"] = grade_judge.write_plan(g, modes_compare.GATE_ID, "plan", plan)
        self.judgings["mode-divergence"] = Judging("mode-divergence", modes_judge, roles, driver)

    # -------------------------------------------------------------------------------------------- tests-msan, tests-tsan

    def _request_sanitizer(self, mode):
        attributes = grade_sanmodes.results_attributes_from(
            self.layout.attributes(graph_layout.RESULTS, graph_layout.RESULTS_ATTRIBUTES))
        blockers = grade_sanmodes.msan_blockers_from(
            self.layout.attributes(graph_layout.FACTS, graph_layout.BLOCKER_ATTRIBUTES)) if mode == "msan" else {}
        chosen, _ = sanitizer_tests_judge.scope(mode, sorted(attributes), attributes, blockers)
        if chosen:
            self.requests["tests-" + mode] = graph_evidence.Request(MODE_PLATFORMS[mode], tuple(chosen))
        self.notes["tests-" + mode] = (attributes, blockers, chosen)

    def _collect_sanitizer(self, stage, mode):
        """`grade_sanmodes._plan`, from E1; only when the head built clean in release and san (its step's condition)."""
        g = self.g
        attributes, blockers, chosen = self.notes["tests-" + mode]
        plan = {"attributes": attributes, "blockers": blockers, "build": None}
        driver = None
        if chosen:
            grade_steps._expected_input(g)   # a missing list is exit 2 before the build, as it always was
            answer = stage.answer(self.requests["tests-" + mode])
            driver = _counts(answer)
            if answer.exit_code != 0 and grade_sanmodes.STARTUP.search(answer.failures):
                plan["build"] = {"exit_code": answer.exit_code, "startup": True, "outcomes": []}
            else:
                plan["build"] = {"exit_code": answer.exit_code, "startup": False, "outcomes": grade_build.collect_outcomes_from(
                    g.tree, list(chosen), answer.results, os.path.join(g.test_results, mode))}
        gate = "tests-" + mode
        self.judgings[gate] = Judging(gate, sanitizer_tests_judge, {
            "task": g.args.task, "plan": grade_judge.write_plan(g, gate, "plan", plan), "release": g.built.get("release"),
            "results": os.path.join(g.test_results, mode),
            "expected": grade_steps._product_input(g, grade_steps.EXPECTED_NAME),
            "approvals": g.approvals_resolved}, driver)

    # -------------------------------------------------------------------------------------------- the judges

    def _judge_checks(self):
        g = self.g
        for gate, roles in (("contract", lambda: {"task": g.args.task, "gitfacts": g.gitfacts}),
                            ("suppressions", lambda: {"gitfacts": g.gitfacts, "approvals": g.approvals_resolved,
                                                      "product": g.args.product})):
            if self.selected(gate):
                module = contract_judge if gate == "contract" else suppressions_judge
                self.judgings[gate] = Judging(gate, module, roles())
        if self.selected("buckfiles") and g.status.get("assemble") == "PASS":
            self.deferred("buckfiles", self._judge, "buckfiles", buckfiles_judge, self._buckfiles_inputs, None)
        built = g.facts if isinstance(g.facts, grade_checks.FactsBuild) else None
        if self.selected("semantic-suppressions") and built is not None:
            self.judgings["semantic-suppressions"] = Judging("semantic-suppressions", semantic_judge,
                                                             grade_checks.fact_inputs(g, built), built.metadata)
        if self.selected("symbols") and built is not None:
            declared = lambda: grade_sanmodes.declared_threads_from(   # noqa: E731
                self.layout.attributes(graph_layout.RESULTS, graph_layout.RESULTS_ATTRIBUTES))
            self.deferred("symbols", self._judge, "symbols", symbols_judge,
                          lambda grading: grade_checks.fact_inputs(grading, built, grade_checks.symbols_roles(grading, declared)),
                          built.metadata)
        if self.selected("layering"):
            self.deferred("layering", self._judge_layering, built)
        if self.selected("decoupling"):
            self.deferred("decoupling", self._judge_decoupling, built)

    def _judge(self, gate, module, roles, driver):
        self.judgings[gate] = Judging(gate, module, roles(self.g), driver)

    def _buckfiles_inputs(self, g):
        """`grade_checks.buckfiles_inputs` with the product's files from the clone: this runs between Buck2 commands, and
        Buck2's file watcher fails the next one on an open in the tree of a file whose name it cannot hold
        (`graph_judges.product_files`)."""
        return grade_checks.buckfiles_inputs(g, graph_judges.product_files(g))

    def _judge_layering(self, built):
        """`grade_checks.layering_gate`: no file, the judge over nothing; else the file must load (exit 2 at the gate's
        turn, before the toolchain check), and the facts are judged against it."""
        path = os.path.join(os.path.dirname(self.g.args.product), grade_checks.ARCHITECTURE_FILE)
        if not os.path.isfile(path):
            self.judgings["layering"] = Judging("layering", layering_judge, {role: None for role in layering_judge.ROLES})
            return
        self.notes["layering-file"] = True
        layering.load(path)
        if built is not None:
            self.judgings["layering"] = Judging("layering", layering_judge, grade_checks.fact_inputs(
                self.g, built, lambda facts: {"architecture": path}), built.metadata)

    def _judge_decoupling(self, built):
        """`grade_decoupling.decoupling_gate`: as `_judge_layering`, with `decoupling.toml`."""
        g = self.g
        path = os.path.join(os.path.dirname(g.args.product), decoupling_config.FILE_NAME)
        if not os.path.isfile(path):
            self.judgings["decoupling"] = Judging("decoupling", decoupling_judge,
                                                  {role: None for role in decoupling_judge.ROLES})
            return
        self.notes["decoupling-file"] = True
        grade_decoupling.load_config(g)
        if built is not None and g.status.get("assemble") == "PASS":
            self.judgings["decoupling"] = Judging("decoupling", decoupling_judge,
                                                  grade_decoupling.judge_inputs(g, path, built.directory), built.metadata)

    def _judge_applicability(self, built):
        g = self.g
        sourced = self.notes["structure-modules"]
        plan = grade_judge.write_plan(g, applicability.GATE_ID, "plan", {"sourced": sorted(sourced)})
        self.judgings["applicability"] = Judging("applicability", applicability_judge, {
            "facts": built.directory, "structure": os.path.join(g.work, "structure-facts"),
            "policy": grade_policy.policy_path(g), "third_party": facts_third_party.DEFAULT_DIR, "plan": plan},
            outputs=tuple(applicability_judge.OUTPUTS))

    def _judge_sanitizers(self, stage):
        g = self.g
        for mode in SANITIZER_MODES:
            gate = "tests-" + mode
            if gate in self.notes and g.built.get("release") is not None and g.built.get("san") is not None:
                self.deferred(gate, self._collect_sanitizer, stage, mode)

    def _judge_tests(self):
        g = self.g
        for mode in grade_context.MODES:
            gate = "tests-" + mode
            if self.selected(gate) and g.built.get(mode) is not None:
                self.deferred(gate, self._judge_tests_mode, mode)
        if self.selected("tests-stub"):
            self.judgings["tests-stub"] = Judging("tests-stub", tests_stub_judge, {
                "task": g.args.task, "release": g.built.get("release"), "san": g.built.get("san"),
                "expected": grade_steps._product_input(g, grade_steps.EXPECTED_NAME),
                "previous": grade_steps._product_input(g, grade_steps.PREVIOUS_NAME)})

    def _judge_tests_mode(self, mode):
        """`grade_steps.tests_gate_for(mode)`."""
        g = self.g
        expected = grade_steps._expected_input(g)
        previous = grade_steps._product_input(g, grade_steps.PREVIOUS_NAME)
        gate = "tests-" + mode
        self.judgings[gate] = Judging(gate, tests_judge, {
            "task": g.args.task, "results": g.built[mode], "expected": expected,
            "previous": previous if os.path.isfile(previous) else None, "approvals": g.approvals_resolved})


def _with_calls(labels):
    return tuple(text for label in labels for text in (label, label + "[calls]"))


def _counts(answer):
    return {"executed_actions": answer.executed, "cached_actions": answer.cached}


def _build_metadata(answer):
    """`grade_structure.run_build`'s metadata of a build that gave `answer`."""
    metadata = dict(_counts(answer), exit_code=answer.exit_code)
    if answer.exit_code != 0:
        metadata["stderr_tail"] = answer.stderr[-_TAIL_CHARS:]
    return metadata


def _copy_mode(g, answer, labels, directory):
    """`grade_structure._build_mode` after its build: the facts and `[calls]` of each built label copied into `directory`
    as `<index>.json` and `<index>.calls.json`. Returns the labels that built, and the build's metadata."""
    built = []
    for index, label in enumerate(labels):
        facts = grade_structure.output_of(g, answer.results, label)
        calls = grade_structure.output_of(g, answer.results, label, "calls")
        if facts is None or calls is None:
            continue
        grade_structure.copy_file(facts, os.path.join(directory, "%03d.json" % index))
        grade_structure.copy_file(calls, os.path.join(directory, "%03d.calls.json" % index))
        built.append(label)
    return built, _build_metadata(answer)
