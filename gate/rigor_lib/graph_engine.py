"""The graph engine of `rigor grade` (#364, part (a); docs/design/grade-graph.md 2.3; docs/grade.md "Engines").

`rigor grade --engine graph` grades the gates up to `tests-stub` in stages over the head tree's one daemon:

  1. the driver's steps, in pipeline order: `clone`, the witness checks of `contract` (`check_witness_inputs`),
     `assemble` and `toolchain` (grade_steps, grade_toolchain), their results kept for `grade.run_gates`, which
     baselines them as it baselines every result; an exception stops here as it stops the in-process pipeline;
  2. Q: one `buck2 uquery` (graph_layout), when `assemble` and `toolchain` passed (otherwise no gate that builds runs);
  3. E1: the evidence of every gate in two `buck2 build`s, `facts` and `build` before `gate-structure` is written and
     the rest after (graph_plan, graph_evidence), copied where the in-process planners copy it;
  4. J1: every judgement in one `buck2 build`, each a cached action (graph_judges);
  5. `grade.run_gates`, with a step per gate that decides, from the statuses of the gates before it, exactly as the
     in-process step does, whether the gate runs, and then takes J1's judgement with the driver's metadata (or raises
     what the in-process planner raised there).

The gates after `tests-stub` (fuzz to mutants-witness) run in process as before (part (b) of #364 makes them E2 and J2);
they read what the in-process steps leave on the grading (`facts`, `built`, `applicability`), which the stages set.
When step 1 stops (an internal error before the tree is complete) nothing is staged and every step is the in-process
one; the pipeline then stops at the same gate.
"""

import os

from rigor_lib import grade_checks, grade_pipeline, grade_steps, grade_structure, grade_toolchain
from rigor_lib import graph_evidence, graph_judges, graph_layout, graph_plan, jsonio, judge_io
from rigor_lib.errors import InternalError

DRIVER = ("clone", "assemble", "toolchain")
LAST = "tests-stub"
_IDS = [gate for gate, _ in grade_pipeline.GATES]
STAGED = tuple(_IDS[:_IDS.index(LAST) + 1])
APPLICABILITY_TABLE = "applicability.json"


class Recorded(Exception):
    """An internal error a judge action recorded (or J1 could not judge): `recorded` is the `error` of the gate's
    result, the text the in-process engine writes for the same exception (`judge_io.error_text`)."""

    def __init__(self, text):
        super().__init__(text)
        self.recorded = text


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
    """Steps 2 to 4, run when constructed, and the step of each staged gate over their outcome."""

    def __init__(self, g):
        buildable = g.status.get("assemble") == "PASS" and g.status.get("toolchain") == "PASS"
        self.plan = graph_plan.Plan(g, graph_layout.query(g.tree) if buildable else None)
        self.plan.request()
        stage = graph_evidence.Builds(g.tree, g.work, g.args.uncached, self.plan.requests.values())
        stage.build(self.plan.phases()[0])
        self.plan.write_structure()
        stage.build(self.plan.phases()[1])
        self.plan.collect(stage)
        self.judged = graph_judges.run(g, self.plan.judgings, g.args.uncached)

    def step(self, gate):
        rules = {
            "contract": self._judged, "suppressions": self._judged, "tests-stub": self._judged,
            "buckfiles": self._buckfiles, "semantic-suppressions": self._fact_gate, "symbols": self._fact_gate,
            "layering": self._layering, "decoupling": self._decoupling, "build": self._build,
            "structure": self._structure, "mode-divergence": self._modes, "applicability": self._applicability,
            "tests-release": self._tests, "tests-san": self._tests, "tests-msan": self._sanitizer,
            "tests-tsan": self._sanitizer,
        }
        rule = rules[gate]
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
