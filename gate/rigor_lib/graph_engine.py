"""The graph engine of `rigor grade` (#364; docs/design/grade-graph.md 2.3; docs/grade.md "Engines").

`rigor grade --engine graph` grades every gate in stages over the head tree's one daemon, its `buck2` commands these:

  1. the driver's steps, in pipeline order: `clone`, the witness checks of `contract` (`check_witness_inputs`),
     `assemble` and `toolchain` (grade_steps, grade_toolchain), their results kept for `grade.run_gates`, which
     baselines them as it baselines every result; an exception stops here as it stops the in-process pipeline;
  2. Q: one `buck2 uquery` (graph_layout), when `assemble` and `toolchain` passed (otherwise no gate that builds runs),
     after `gate-perf` is written (graph_later);
  3. B1: E1's first build, the evidence of `facts` and `build` (graph_plan, graph_evidence), while no `gate-structure`
     exists, as in process;
  4. B2: E1's second build, the evidence of `structure`, `mode-divergence` and the sanitizer modes, once `gate-structure`
     is written, beside J1's judges of every gate up to `tests-stub` whose evidence B1 gave (graph_judges);
  5. B3, at the turn of the first gate of `graph_plan.SECOND`: the judges of those gates, beside stage E2, the evidence
     of `fuzz`, `sim`, `oracle`, `perf` and `mutants`, when the head built and its tests can pass (`buildable`);
  6. B4, at `fuzz`'s turn: J2, the judges of the gates after `tests-stub` (graph_later), and, only for a grade that
     builds the witness tree, the witness tree's own query, build and judges in its own daemon, after the head's stops.

Every command of the head tree has the same configuration flags (`graph_later.config_flags`). The step of each gate
decides, from the statuses of the gates before it, exactly as the in-process step does, whether the gate runs, and then
takes its judgement with the driver's metadata (or raises what the in-process planner raised there). Each build's actions
are counted from its own event log (graph_events), with no command of its own. When step 1 stops (an internal error
before the tree is complete) nothing is staged and every step is the in-process one; the pipeline then stops at the same
gate.
"""

import os

from rigor_lib import baselines, grade_checks, grade_pipeline, grade_steps, grade_structure, grade_toolchain
from rigor_lib import graph_evidence, graph_judges, graph_later, graph_layout, graph_plan, jsonio, judge_io
from rigor_lib.errors import InternalError

DRIVER = ("clone", "assemble", "toolchain")
LAST = "tests-stub"
_IDS = [gate for gate, _ in grade_pipeline.GATES]
FIRST = tuple(_IDS[:_IDS.index(LAST) + 1])      # judged by J1 (part (a)); the rest by J2 (graph_later)
STAGED = tuple(_IDS)
APPLICABILITY_TABLE = "applicability.json"
# What `fuzz`, `sim`, `oracle`, `perf` and `mutants` need before they build (the `REQUIRED` of each): E2 is built when
# these pass, with the toolchain.
REQUIRED = ("assemble", "buckfiles", "build", "tests-release", "tests-san")


Recorded = graph_judges.Recorded


def _selected(g, gate):
    chosen = getattr(g, "selected", None)
    return chosen is None or gate in chosen


def _prepare(g):
    """Step 1: {gate: GateResult, None or the exception} of the driver's steps, and whether every one finished. The
    results are the steps' own: `grade.run_gates` baselines them when it replays them, once, as it does every result.
    The status the stages read is the step's (no driver gate is in `baselines.CHECKS`, so a baseline cannot change it)."""
    steps = dict(grade_pipeline.GATES)
    done = {}
    for gate in STAGED:
        if not _selected(g, gate) or (gate not in DRIVER and gate != "contract"):
            continue
        try:
            if gate == "contract":
                grade_steps.check_witness_inputs(g)
                continue
            result = steps[gate](g)
        except Exception as exc:  # the in-process pipeline stops at this gate
            if gate != "contract":
                done[gate] = exc
            return done, False
        done[gate] = result
        if result is not None:
            g.status[gate] = result.status
    return done, True


def _replayed(outcome):
    def step(g):
        if isinstance(outcome, Exception):
            raise outcome
        return outcome
    return step


def steps(g):
    """{gate: step} for `grade.run_gates` (module docstring)."""
    done, complete = _prepare(g)
    replayed = {gate: _replayed(outcome) for gate, outcome in done.items()}
    if not complete:
        return replayed
    try:
        stages = Stages(g)
    except Exception as exc:  # a stage itself failed: the grade stops at the first staged gate, never judged
        stages = Failed(exc)
    found = {gate: stages.step(gate) for gate in STAGED if gate not in DRIVER}
    found.update(replayed)
    return found


class Failed:
    """The stages that raised `error`: every staged gate raises it."""

    def __init__(self, error):
        self.error = error

    def step(self, gate):
        def failed(g):
            raise self.error
        return failed


class Stages:
    """Steps 2 to 4, run when constructed, B3 and B4 when a gate first needs them, and the step of each staged gate over
    their outcome."""

    def __init__(self, g):
        self.g = g
        buildable = g.status.get("assemble") == "PASS" and g.status.get("toolchain") == "PASS"
        self.flags = graph_later.config_flags(g) if buildable else []
        self.later = graph_later.Later(g, self)
        g.graph = self.later
        if buildable:
            self.later.write_perf()
        self.plan = graph_plan.Plan(g, graph_layout.query(g.tree, self.flags) if buildable else None)
        self.plan.request()
        first, second = self.plan.phases()
        self.builds = graph_evidence.Builds(g.tree, g.work, g.args.uncached, self.plan.requests.values(), self.flags,
                                            prefix="b")
        self.judges = graph_judges.Judges(g)
        self.builds.build(first)
        self.plan.collect_first(self.builds)
        early = dict(self.plan.judgings)
        self.plan.write_structure()
        stage = self.builds.build(second, self.judges.add(early))
        self.judged = self.judges.read(sorted(early), stage)
        self.plan.collect_second(self.builds)
        self.second = {gate: judging for gate, judging in self.plan.judgings.items() if gate not in early}
        self.e2_done = False

    def flags_of(self, tree):
        """The configuration flags of every command in `tree`: the head tree's (`config_flags`); none in the witness
        tree, which builds no `sim`."""
        return self.flags if tree == self.g.tree else []

    def buildable(self, g):
        """Whether the gates after `tests-stub` that build can run: the toolchain passed and each of `REQUIRED` passed,
        or will at its turn, as its step decides from J1's judgement (baselined as `grade.run_gates` baselines it)."""
        if g.status.get(grade_toolchain.GATE_ID) != "PASS":
            return False
        for gate in REQUIRED:
            status = g.status.get(gate)
            if gate in ("tests-release", "tests-san"):
                try:
                    result = self.step(gate)(g)
                    result = None if result is None else baselines.apply(g, result)
                except Exception:  # the pipeline stops at that gate
                    return False
                status = None if result is None else result.status
            if status != "PASS":
                return False
        return True

    def e2(self, g):
        """B3 (module docstring), once."""
        if self.e2_done:
            return
        self.e2_done = True
        requests = self.later.requests_of(self.plan.layout is not None and self.buildable(g))
        stage = self.builds.build(requests, self.judges.add(self.second))
        self.judged.update(self.judges.read(sorted(self.second), stage))
        self.later.after_build()

    def step(self, gate):
        rules = {
            "contract": self._judged, "suppressions": self._judged, "tests-stub": self._judged,
            "buckfiles": self._buckfiles, "semantic-suppressions": self._fact_gate, "symbols": self._fact_gate,
            "layering": self._layering, "decoupling": self._decoupling, "build": self._build,
            "structure": self._structure, "mode-divergence": self._modes, "applicability": self._applicability,
            "tests-release": self._tests, "tests-san": self._tests, "tests-msan": self._sanitizer,
            "tests-tsan": self._sanitizer,
        }
        if gate in graph_later.GATES:
            return self.later.step(gate)
        rule = rules[gate]
        if gate in graph_plan.SECOND:
            def second(g):
                self.e2(g)
                return rule(g, gate)
            return second
        return lambda g: rule(g, gate)

    def _raise_planned(self, gate):
        if gate in self.plan.errors:
            raise self.plan.errors[gate]

    def _judged(self, g, gate, driver=None):
        """J1's judgement of `gate`, with the driver's metadata (`grade_judge.run`)."""
        self._raise_planned(gate)
        judging = self.plan.judgings.get(gate)
        if judging is None or gate not in self.judged:
            raise InternalError("the graph engine planned no judgement of %s" % gate)
        result, error, _ = self.judged[gate]
        if error is not None:
            raise Recorded(error)
        return judge_io.merged(result, judging.driver if driver is None else driver)

    def _facts(self, g):
        """`grade_checks.build_facts` at a fact user's turn: the FactsBuild, or None (NOT_RUN)."""
        self._raise_planned("facts")
        return g.facts if isinstance(g.facts, grade_checks.FactsBuild) else None

    def _buckfiles(self, g, gate):
        if g.status.get("assemble") != "PASS":
            return None
        return self._judged(g, gate)

    def _fact_gate(self, g, gate):
        def judged(grading):
            if grading.status.get("assemble") != "PASS" or self._facts(grading) is None:
                return None
            return self._judged(grading, gate)
        return grade_toolchain.needs_toolchain(gate, judged)(g)

    def _layering(self, g, gate):
        self._raise_planned(gate)
        if "layering-file" not in self.plan.notes:
            return self._judged(g, gate)
        return self._fact_gate(g, gate)

    def _decoupling(self, g, gate):
        self._raise_planned(gate)
        if "decoupling-file" not in self.plan.notes:
            return self._judged(g, gate)

        def judged(grading):
            if any(grading.status.get(before) != "PASS" for before in ("assemble", "buckfiles")):
                return None
            if self._facts(grading) is None:
                return None
            return self._judged(grading, gate)
        return grade_toolchain.needs_toolchain(gate, judged)(g)

    def _build(self, g, gate):
        def judged(grading):
            if grading.status.get("assemble") != "PASS":
                return None
            return self._judged(grading, gate)
        return grade_toolchain.needs_toolchain(gate, judged)(g)

    def _structure(self, g, gate):
        def judged(grading):
            if not grade_structure.structure_enabled(grading):
                return None
            self._raise_planned(gate)
            grading.structure_modules = self.plan.notes["structure-modules"]
            return self._judged(grading, gate)
        return grade_toolchain.needs_toolchain(gate, judged)(g)

    def _modes(self, g, gate):
        def judged(grading):
            if not grade_structure.structure_enabled(grading):
                return None
            return self._judged(grading, gate)
        return grade_toolchain.needs_toolchain(gate, judged)(g)

    def _applicability(self, g, gate):
        """`grade_applicability.applicability_gate`: J1's table where `fuzz`, `sim` and `mutants` read it."""
        if g.status.get("structure") not in ("PASS", "FAIL") or self._facts(g) is None:
            return None
        self._raise_planned(gate)
        path = os.path.join(g.work, APPLICABILITY_TABLE)
        judging = self.plan.judgings.get(gate)
        if judging is None or gate not in self.judged:
            raise InternalError("the graph engine planned no judgement of %s" % gate)
        result, error, outputs = self.judged[gate]
        if error is not None:
            raise Recorded(error)
        jsonio.write_atomic(path, jsonio.read_bytes(outputs["table"]))
        g.applicability = path
        return judge_io.merged(result, {"table": path})

    def _tests(self, g, gate):
        if g.built.get(gate[len("tests-"):]) is None:
            return None
        return self._judged(g, gate)

    def _sanitizer(self, g, gate):
        def judged(grading):
            if grading.built.get("release") is None or grading.built.get("san") is None:
                return None
            return self._judged(grading, gate)
        return grade_toolchain.needs_toolchain(gate, judged)(g)
