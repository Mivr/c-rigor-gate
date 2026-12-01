"""How `rigor grade` calls a judge (#359): write its manifest and plan under `<work>/judges/`, read the manifest back,
judge in process, and add the driver's metadata (judge_io.merged). The manifest is the only way in, so a judge cannot
read the Grading; the files stay in `--work` as the record of what each gate judged (docs/judges.md)."""

import os

from rigor_lib import input_snapshot, jsonio, judge_io
from rigor_lib.grade_context import JUDGES_DIR


def _path(g, name):
    directory = os.path.join(g.work, JUDGES_DIR)
    os.makedirs(directory, exist_ok=True)
    return os.path.join(directory, name)


def write_plan(g, gate, name, document):
    """Write `<work>/judges/<gate>.<name>.json` (what the planner learned from Buck2) and return its path."""
    path = _path(g, "%s.%s.json" % (gate, name))
    jsonio.write_atomic(path, jsonio.canonical_dumps(document))
    return path


def work_path(g, name):
    """`<work>/judges/<name>`, the directory made."""
    return _path(g, name)


def manifest_record(g, gate, inputs):
    """Write `<work>/judges/<gate>.json`, the manifest of `gate` over {role: path or None}; returns its path. The graph
    engine (#364) writes it too, as the record of what its judge action judged, with the grading's paths."""
    path = _path(g, gate + ".json")
    jsonio.write_atomic(path, judge_io.manifest_bytes(gate, inputs))
    return path


def judgement(g, module, inputs, gate=None):
    """(GateResult or None, outputs) of `module` for `gate` (default: its one gate) over {role: path or None}."""
    gate = module.GATES[0] if gate is None else gate
    path = manifest_record(g, gate, inputs)
    return judge_io.judge(module, judge_io.parse_manifest(jsonio.read_bytes(path)))


def perf_snapshot(g):
    """The snapshot of the grade's `--perf` bundle under `<work>/inputs`, or None without one."""
    if getattr(g, "perf", None) is None:
        return None
    return os.path.join(g.work, input_snapshot.INPUTS_DIR, input_snapshot.PERF_NAME)


def only(module, **given):
    """The roles of `module`, every one null but those `given` (a gate a planner decides before it learns anything)."""
    unknown = set(given) - set(module.ROLES)
    if unknown:
        raise ValueError("%s has no role %s" % (module.__name__, sorted(unknown)))
    return {role: given.get(role) for role in module.ROLES}


def run(g, module, inputs, driver=None, gate=None):
    """The result of `module` for `gate`, with the driver's metadata `driver` merged in (None: NOT_RUN). In the graph
    engine (#364, `g.graph`, graph_later), while it records a step, the judgement is asked of a judge action instead."""
    graph = getattr(g, "graph", None)
    if graph is not None and graph.recording:
        return graph.judge(g, module, inputs, driver, gate)
    result, _ = judgement(g, module, inputs, gate)
    return judge_io.merged(result, driver)
