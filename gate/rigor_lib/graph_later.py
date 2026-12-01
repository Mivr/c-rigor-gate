"""The gates after `tests-stub` in the graph engine (#364, part (b); docs/design/grade-graph.md 2.3; docs/grade.md
"Engines"): `fuzz`, `sim`, `oracle`, `perf`, `mutants`, `witness-tests` and `mutants-witness`.

Their planners are the in-process steps themselves (grade_fuzz, grade_sim, grade_oracle, perf_gate, grade_mutants,
grade_witness), run with this object on the grading (`g.graph`). A step asks it, where it would ask Buck2, for the
answer of a stage, and gives it, where it would judge in process, the judgement to make (`grade_judge.run` records it
while `recording`). So what each gate decides, copies and judges is the in-process code's, over the same evidence:

  * its queries are answered from stage Q (`query`, `layout`: graph_layout, which asks the later planners' queries too);
  * its builds from the build that built its requests (`answer`, `mutants_outcomes`): stage E2, the evidence of `fuzz`,
    `sim`, `oracle`, `perf` and `mutants` in one `buck2 build` beside the judges of the gates E1's second build gave
    evidence to (graph_engine), made when the head's tree built and its tests can pass (`requests`), as speculative as
    E1: a gate that then does not run discards its evidence;
  * its judgement from stage J2, one `buck2 build` of every judge the steps of `fuzz` to `mutants` asked for, run at
    `fuzz`'s turn, when every status they read is known (`batch`); `witness-tests` and `mutants-witness` join it when no
    witness tree is built (`witness_judged` empty), `mutants-witness` reading the head's `mutants` judgement in the same
    build (`after`, rules/grade_graph.bzl);
  * a gate the batch did not plan is planned at its own turn and its judges built then (`plan_now`): `witness-tests`
    that builds the witness tree, which stops the head tree's daemon first (#357), builds the witness tree in two
    commands of its own daemon (`witness_build`: the query of its results, then both modes and the mutants
    `mutants-witness` will judge), and judges both witness gates in a third.

The packages the in-process steps write and remove are written before the build that needs them: `gate-perf` before Q
(its `c_perf` binaries are part of the layout `mutants` reads), `gate-oracle` and `gate-mutants` before E2. Where the
in-process grade has `gate-perf` at a moment, `perf_present` says so, and the layouts read then hold it.
"""

import os

from rigor_lib import baselines, build_judge, grade_build, grade_context, grade_fuzz, grade_judge, grade_mutants
from rigor_lib import grade_oracle, grade_packages, grade_pipeline, grade_policy, grade_sim, grade_tier, grade_toolchain
from rigor_lib import grade_witness, graph_evidence, graph_judges, graph_layout, graph_plan, jsonio, judge_io
from rigor_lib import mutants_plan, perf_package, perf_policy, role_judge, sim_policy
from rigor_lib.errors import InternalError

LATER = ("fuzz", "sim", "oracle", "perf", "mutants")
WITNESS = (grade_witness.TESTS_ID, grade_witness.MUTANTS_ID)
GATES = LATER + WITNESS
RELEASE = graph_evidence.RELEASE
FUZZ_PLATFORM, SAN_PLATFORM = "linux_fuzz", "linux_san"
HEAD_RESULT = "mutants.result.json"   # the head's `mutants` judgement as `mutants-witness` reads it (`head_document`)


class Defer(Exception):
    """A step that would build the witness tree while the batch is planned: it is planned at its own turn."""


class Pending:
    """What `grade_judge.run` returns while a step is recorded: the judgement is made by a judge action."""

    def __init__(self, gate):
        self.gate = gate


def _selected(g, gate):
    chosen = getattr(g, "selected", None)
    return chosen is None or gate in chosen


def config_flags(g):
    """The `-c` flags of the in-process `sim` builds (`grade_sim._build`), given to every command of the head tree so
    that its daemon keeps one configuration; only `rules/sim.bzl` reads them. A salt or policy that cannot be read gives
    none: the `sim` step raises at its turn, as in process, before anything of sim is built."""
    flags = []
    try:
        salt = grade_sim._salt_hex(g)
        soak = sim_policy.load_policy(grade_policy.policy_path(g)).soak_required(grade_tier.tier_of(g))
    except Exception:  # the step raises it at its turn
        return flags
    if salt:
        flags += ["-c", "rigor.sim_salt=" + salt]
    if soak:
        flags += ["-c", "rigor.sim_soak_days=%d" % soak]
    return flags


class Later:
    """The graph engine's answers to the later planners (module docstring). `stages` is graph_engine.Stages."""

    def __init__(self, g, stages):
        self.g, self.stages = g, stages
        self.recording = False
        self.batching = False
        self.batched = False
        self.recorded = {}        # gate -> graph_plan.Judging asked for while recording
        self.outcomes = {}        # gate -> Pending, None (NOT_RUN) or the exception its step raised
        self.judged = {}          # gate -> (GateResult or None, error or None, outputs)
        self.requests = {}        # name -> graph_evidence.Request of E2 (and of the witness tree's build)
        self.perf_error = None    # why `gate-perf` could not be written before Q
        self.perf_present = False
        self.oracle_label = None
        self.mutants_written = None   # the modules `gate-mutants` of the head tree holds
        self.witness = None       # the witness tree's builds (graph_evidence.Builds), once it is built
        self.witness_judges = None
        self.witness_modules = None

    # ------------------------------------------------------------------------------------------- before Q

    def write_perf(self):
        """`gate-perf` before Q, when the policy declares perf targets; what the in-process write would raise is kept
        for the step that writes it (`perf_write`)."""
        g = self.g
        try:
            targets = perf_policy.load(grade_policy.policy_path(g), getattr(g, "perf", None))
            if targets:
                perf_package.write(g.tree, targets)
        except Exception as exc:  # the in-process step raises it at its turn
            self.perf_error = exc

    def perf_write(self, tree, targets):
        """`perf_package.write` of an in-process step: `gate-perf` is already there (`write_perf`); the moment it would be
        written in process is recorded (`perf_present`)."""
        if tree != self.g.tree:
            raise InternalError("the graph engine writes gate-perf only in the head tree")
        if self.perf_error is not None:
            raise self.perf_error
        if self.perf_present:
            raise InternalError("%s exists in the grading tree before the gate package was written" % perf_policy.PACKAGE)
        if not grade_packages.exists(tree, perf_policy.PACKAGE):
            raise InternalError("the graph engine wrote no gate-perf for %d perf targets" % len(targets))
        self.perf_present = True

    def perf_remove(self, tree):
        self.perf_present = False

    # ------------------------------------------------------------------------------------------- queries (stage Q)

    def query(self, kind):
        """`buck2 uquery 'kind(KIND, //...)'` as the in-process step reads it: (code, text, stderr)."""
        layout = self.stages.plan.layout
        if layout is None:
            raise InternalError("the graph engine has no layout to answer kind(%s, //...)" % kind)
        if layout.error is not None:
            return 1, "", layout.error
        return 0, "".join(label + "\n" for label in layout.labels(kind)), ""

    def layout(self, tree):
        """`grade_mutants.read_layout` of the head tree, with `gate-perf` where the in-process grade has it now."""
        if tree != self.g.tree:
            raise InternalError("the graph engine reads the layout of the head tree only")
        layout = self.stages.plan.layout
        if layout is None:
            raise InternalError("the graph engine has no layout of the head tree")
        perf = self.perf_present

        def labels(pattern):
            return layout.with_perf(pattern) if perf else layout.labels(pattern)

        def attributes(pattern, regex):
            return layout.with_perf(pattern, regex) if perf else layout.attributes(pattern, regex)
        return grade_mutants.layout_from(
            layout.attributes(graph_layout.RESULTS, graph_layout.TEST_ATTRIBUTE),
            attributes(graph_layout.MODULES, graph_layout.MODULE_ATTRIBUTES), labels(graph_layout.BINARIES),
            layout.attributes(graph_layout.FUZZ, graph_layout.BINARY_ATTRIBUTE),
            layout.attributes(graph_layout.SIM_RUN, graph_layout.BINARY_ATTRIBUTE), self._libraries)

    def _libraries(self, labels):
        """`grade_mutants.read_layout`'s question for the libraries of other cells: Q's answer for the packages it
        covers, Buck2's for any other (one more query, as in process)."""
        layout = self.stages.plan.layout
        inside = [label for label in labels if graph_layout.covered(label)]
        found = layout.libraries(inside)
        outside = [label for label in labels if not graph_layout.covered(label)]
        if outside:
            found.update(grade_mutants.query_libraries(self.g.tree, outside, self.stages.flags))
        return found

    # ------------------------------------------------------------------------------------------- stage E2

    def requests_of(self, buildable):
        """E2's requests (module docstring); `buildable`: the head built and its tests can pass (graph_engine)."""
        g = self.g
        if not buildable or role_judge.is_test_author(g.args.task):
            return []
        for gate, request in (("fuzz", self._request_fuzz), ("sim", self._request_sim), ("oracle", self._request_oracle),
                              ("perf", self._request_perf), ("mutants", self._request_mutants)):
            if _selected(g, gate):
                try:
                    request()
                except Exception:  # the step raises it at its turn, before it builds anything
                    continue
        return list(self.requests.values())

    def _labels(self, kind):
        code, text, _ = self.query(kind)
        return [] if code != 0 else [line for line in text.splitlines() if line]

    def _request_fuzz(self):
        labels = self._labels(grade_fuzz.KIND)
        if labels:
            self.requests["fuzz"] = graph_evidence.Request(FUZZ_PLATFORM, tuple(
                "%s[%s]" % (label, name) for label in labels for name in grade_fuzz.OUTPUTS))

    def _request_sim(self):
        labels = self._labels(grade_sim.KIND)
        if not labels:
            return
        policy = sim_policy.load_policy(grade_policy.policy_path(self.g))
        soak = grade_sim.soak_labels(labels, policy) if policy.soak_required(grade_tier.tier_of(self.g)) else ()
        san = ["%s[%s]" % (label, name) for label in labels for name in grade_sim.SAN_OUTPUTS]
        san += ["%s[soak]" % label for label in labels if label in soak]
        self.requests["sim-san"] = graph_evidence.Request(SAN_PLATFORM, tuple(san))
        self.requests["sim-release"] = graph_evidence.Request(RELEASE, tuple(
            "%s[%s]" % (label, name) for label in labels for name in grade_sim.RELEASE_OUTPUTS))

    def _request_oracle(self):
        due, policy, path, bundle = grade_oracle.preflight(self.g)
        if not due:
            return
        grade_oracle.write_package(self.g.tree, policy.replayer, path, bundle, due)
        self.oracle_label = grade_packages.label(grade_oracle.TARGET, self.g.tree)
        self.requests["oracle"] = graph_evidence.Request(SAN_PLATFORM, (self.oracle_label,))

    def _request_perf(self):
        targets = perf_policy.load(grade_policy.policy_path(self.g), getattr(self.g, "perf", None))
        if targets:
            labels = sorted({t.label for t in targets})
            self.requests["perf"] = graph_evidence.Request(RELEASE, tuple(grade_packages.label(label, self.g.tree)
                                                                          for label in labels))

    def _request_mutants(self):
        g = self.g
        listed = grade_policy.load_modules(grade_policy.policy_path(g))
        targets = perf_policy.load(grade_policy.policy_path(g), getattr(g, "perf", None))
        present, self.perf_present = self.perf_present, bool(targets)
        try:
            layout = grade_mutants.read_graded_layout(g, grade_build.TreeRun(g.tree, g.work))
        finally:
            self.perf_present = present
        modules = grade_mutants.plan(layout, listed, perf_policy.by_module(targets)).modules
        if not modules:
            return
        grade_mutants.write_package_files(g.tree, modules)
        self.mutants_written = [m.label for m in modules]
        self.requests.update(self._chunk_requests("mutants", g.tree, modules))

    @staticmethod
    def _chunk_requests(prefix, tree, modules):
        labels = [mutants_plan.target_label(m) for m in modules]
        requests = {}
        for number, indexes in enumerate(grade_mutants.chunks_of(len(modules))):
            wanted = [grade_packages.label(labels[i], tree) for i in indexes]
            wanted += sorted(grade_packages.label(labels[i] + "[perf]", tree) for i in indexes if modules[i].perf)
            requests["%s-%03d" % (prefix, number)] = graph_evidence.Request(RELEASE, tuple(wanted))
        return requests

    def after_build(self):
        """After E2: `gate-oracle` removed, as the in-process step removes it after its build."""
        if self.oracle_label is not None:
            grade_oracle.remove_package(self.g.tree)

    def answer(self, name):
        """The Answer of E2's (or the witness tree's) request `name`, as (results, exit code, stderr, executed, cached)."""
        request = self.requests.get(name)
        if request is None:
            raise InternalError("the graph engine built no evidence %s" % name)
        builds = self.witness if name.startswith("witness-") else self.stages.builds
        answer = builds.answer(request)
        return answer.results, answer.exit_code, answer.stderr, answer.executed, answer.cached

    def mutants_package(self, run, modules):
        """`grade_mutants.write_package`: the package E2 (or the witness tree's build) built; its BUCK file's sha256."""
        written = self.mutants_written if run.tree == self.g.tree else self.witness_modules
        if written != [m.label for m in modules]:
            raise InternalError("the graph engine built the mutants of %s, the step mutates %s" % (
                written, [m.label for m in modules]))
        return jsonio.sha256_hex(mutants_plan.build_file_text(modules).encode("utf-8"))

    def mutants_outcomes(self, run, modules):
        """`grade_mutants._build_chunks`: each chunk's (results, code, stderr, executed, cached, retried)."""
        prefix = "mutants" if run.tree == self.g.tree else "witness-mutants"
        return [self.answer("%s-%03d" % (prefix, number)) + (False,)
                for number in range(len(grade_mutants.chunks_of(len(modules))))]

    # ------------------------------------------------------------------------------------------- judging

    def judge(self, g, module, inputs, driver=None, gate=None):
        """`grade_judge.run` while recording: the Judging the action makes; `Pending` stands for its result."""
        gate = module.GATES[0] if gate is None else gate
        self.recorded[gate] = graph_plan.Judging(gate, module, dict(inputs), driver)
        return Pending(gate)

    def _record(self, gate, step):
        """The outcome of `step(g)` while recording: Pending, None or the exception (for the gate's turn)."""
        self.recording = True
        try:
            outcome = step(self.g)
        except Defer:
            return False
        except Exception as exc:  # the in-process pipeline stops at this gate's turn
            outcome = exc
        finally:
            self.recording = False
        if outcome is not None and not isinstance(outcome, (Pending, Exception)):
            raise InternalError("%s: a step of the graph engine judged in process" % gate)
        self.outcomes[gate] = outcome
        return True

    def batch(self):
        """At `fuzz`'s turn (or the first later gate's): every judgement of `LATER` and, when no witness tree is built,
        of the witness gates, in one build (module docstring)."""
        g = self.g
        self.batched = True
        steps = dict(grade_pipeline.GATES)
        for gate in LATER:
            if _selected(g, gate):
                self._record(gate, steps[gate])
        tests, mutants = WITNESS
        self.batching = True
        try:
            recorded = _selected(g, tests) and self._record(tests, steps[tests])
        finally:
            self.batching = False
        if recorded:
            state = getattr(g, grade_witness.STATE_ATTR, None)
            if _selected(g, mutants) and isinstance(self.outcomes[tests], Pending) and state is not None \
                    and not state.judged and g.status.get(grade_toolchain.GATE_ID) == "PASS":
                self._record_witness_mutants(state, after=isinstance(self.outcomes.get("mutants"), Pending))
        self._judge(self.stages.judges, self.stages.builds, [gate for gate in GATES if gate in self.recorded
                                                             and gate not in self.judged])

    def _record_witness_mutants(self, state, after):
        """`mutants-witness`'s judgement, asked for before its turn (its gating is applied at its turn, `step`); with
        `after`, the head's `mutants` judgement is its `head` role, made in the same build (rules/grade_graph.bzl)."""
        tests, mutants = WITNESS
        self.recording = True
        try:
            outcome = grade_witness._mutants(self.g, state)
        except Exception as exc:  # the in-process pipeline stops at this gate's turn
            outcome = exc
        finally:
            self.recording = False
        self.outcomes[mutants] = outcome
        if isinstance(outcome, Pending) and after:
            judging = self.recorded[mutants]
            judging.roles["head"] = None
            judging.after = {"head": judge_io.AFTER[(mutants, "head")]}

    def _judge(self, judges, builds, gates):
        if not gates:
            return
        labels = judges.add({gate: self.recorded[gate] for gate in gates})
        stage = builds.build([], labels)
        self.judged.update(judges.read(gates, stage))

    def head_document(self):
        """The head's `mutants` result as `mutants-witness` reads it in process (`grade_witness._head_result`, the file
        `grade.run_gates` wrote after the baseline step), without the driver's metadata (`HEAD_RESULT`): that judge
        reads the findings and the judge's own `modules` and `approvals_used` alone, and the driver's keys never meet
        the judge's (`judge_io.merged`). None when `mutants` has no result."""
        result = self.judged.get("mutants", (None,))[0]
        if result is None or self.g.status.get("mutants") is None:
            return None
        path = grade_judge.work_path(self.g, HEAD_RESULT)
        jsonio.write_atomic(path, baselines.apply(self.g, result).to_json_bytes())
        return path

    def plan_now(self, gate):
        """A later gate the batch did not plan: its step recorded now (`witness-tests` with the judgement of
        `mutants-witness`, whose gating is applied at its turn) and its judges built (module docstring)."""
        g = self.g
        tests, mutants = WITNESS
        if gate == mutants:
            self._record_witness_mutants(getattr(g, grade_witness.STATE_ATTR), after=False)
        else:
            self._record(gate, dict(grade_pipeline.GATES)[gate])
        if gate == tests:
            state = getattr(g, grade_witness.STATE_ATTR, None)
            if _selected(g, mutants) and isinstance(self.outcomes[tests], Pending) and state is not None \
                    and g.status.get(grade_toolchain.GATE_ID) == "PASS":
                self._record_witness_mutants(state, after=False)
        judges, builds = self.stages.judges, self.stages.builds
        if self.witness is not None:
            judges, builds = self.witness_judges, self.witness
        self._judge(judges, builds, [g_ for g_ in GATES if g_ in self.recorded and g_ not in self.judged])

    def step(self, gate):
        """The step of `gate` for `grade.run_gates`."""
        def run(g):
            self.stages.e2(g)
            if not self.batched:
                self.batch()
            if gate == WITNESS[1]:
                return grade_toolchain.needs_toolchain(gate, self._witness_mutants)(g)
            if gate not in self.outcomes:
                self.plan_now(gate)
            return self._outcome(gate)
        return run

    def _outcome(self, gate):
        outcome = self.outcomes[gate]
        if isinstance(outcome, Exception):
            raise outcome
        if outcome is None:
            return None
        result, error, _ = self.judged.get(outcome.gate, (None, "InternalError: no judgement of %s" % gate, None))
        if error is not None:
            raise graph_judges.Recorded(error)
        return judge_io.merged(result, self.recorded[gate].driver)

    def _witness_mutants(self, g):
        """`grade_witness.mutants_witness_gate` over the judgement asked for before its turn, or asked for now."""
        if g.status.get(WITNESS[0]) != "PASS" or getattr(g, grade_witness.STATE_ATTR, None) is None:
            return None
        if WITNESS[1] not in self.outcomes:
            self.plan_now(WITNESS[1])
        return self._outcome(WITNESS[1])

    # ------------------------------------------------------------------------------------------- the witness tree

    def building(self):
        """`witness-tests` is about to assemble and build the witness tree: never while the batch is planned (`Defer`)."""
        if self.batching:
            raise Defer()

    def witness_build(self, run, uncached):
        """`grade_build.plan_tree` of the witness tree (`run`), in its own daemon once the head tree's is stopped (#357):
        the query of its results, then one build of both modes and of the mutants `mutants-witness` will judge
        (`witness_mutants`), speculative as E2. Returns (status, driver) as plan_tree does."""
        g = self.g
        self._start_witness(run)
        code, labels, err = grade_build.result_targets(run.tree, self.stages.flags_of(run.tree))
        if code != 0:
            return {"query": "failed", "targets": [], "modes": {}}, {"stderr_tail": err[-4000:]}
        modules = self._witness_modules()
        status, driver = {"query": "ok", "targets": labels, "modes": {}}, {}
        if labels:
            for mode in grade_context.MODES:
                self.requests["witness-build-" + mode] = graph_evidence.Request("linux_" + mode, tuple(labels))
        if modules:
            grade_mutants.write_package_files(run.tree, modules)
            self.witness_modules = [m.label for m in modules]
            self.requests.update(self._chunk_requests("witness-mutants", run.tree, modules))
        wanted = [request for name, request in sorted(self.requests.items()) if name.startswith("witness-")]
        self.witness.build(wanted)
        if not labels:
            return status, driver
        for mode in grade_context.MODES:
            answer = self.witness.answer(self.requests["witness-build-" + mode])
            out_dir = os.path.join(run.test_results, mode)
            entry = {"exit_code": answer.exit_code,
                     "outcomes": grade_build.collect_outcomes_from(run.tree, labels, answer.results, out_dir)}
            driver[mode] = {"executed_actions": answer.executed, "cached_actions": answer.cached}
            if answer.exit_code != 0:
                driver[mode]["stderr_tail"] = answer.stderr[-4000:]
            if build_judge.clean(mode, entry):
                run.built[mode] = out_dir
            status["modes"][mode] = entry
        for counter in ("executed_actions", "cached_actions"):
            driver[counter] = sum(driver[m][counter] for m in grade_context.MODES)
        return status, driver

    def _start_witness(self, run):
        """Stop the head tree's daemon (its last command is done; #357) and set up the witness tree's builds."""
        g = self.g
        if self.witness is not None:
            return
        left = grade_context.kill_daemon(g.tree)
        grade_context.require_stopped(g.tree, left)
        self.witness = graph_evidence.Builds(run.tree, run.work, g.args.uncached, (), self.stages.flags_of(run.tree),
                                             prefix="w")
        self.witness_judges = graph_judges.Judges(g, run.tree)

    def _witness_modules(self):
        """The modules `mutants-witness` mutates in the witness tree (grade_witness.witness_mutant_modules), as its step
        will find them: the head's `mutants` has its judgement by now."""
        state = getattr(self.g, grade_witness.STATE_ATTR)
        return grade_witness.witness_mutant_modules(self.g, state, self.head_document())

    def witness_mutants(self, run, modules):
        """`mutants-witness` builds mutants the witness tree's build did not hold (the witness is the head's but the
        head's result cannot stand in): one more build in the witness tree's daemon."""
        if self.witness_modules == [m.label for m in modules]:
            return
        if self.witness_modules is not None:
            raise InternalError("the witness tree's mutants were built for %s, not %s" % (
                self.witness_modules, [m.label for m in modules]))
        self._start_witness(run)
        grade_mutants.write_package_files(run.tree, modules)
        self.witness_modules = [m.label for m in modules]
        chunks = self._chunk_requests("witness-mutants", run.tree, modules)
        self.requests.update(chunks)
        self.witness.build(list(chunks.values()))
