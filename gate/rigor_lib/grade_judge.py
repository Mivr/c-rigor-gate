"""How `rigor grade` calls a judge (#359): write its manifest and plan under `<work>/judges/`, read the manifest back,
judge in process, and add the driver's metadata (judge_io.merged). The manifest is the only way in, so a judge cannot
read the Grading; the files stay in `--work` as the record of what each gate judged (docs/judges.md)."""

import os

from rigor_lib import jsonio, judge_io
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


def judgement(g, module, inputs, gate=None):
    """(GateResult or None, outputs) of `module` for `gate` (default: its one gate) over {role: path or None}."""
    gate = module.GATES[0] if gate is None else gate
    path = _path(g, gate + ".json")
    jsonio.write_atomic(path, judge_io.manifest_bytes(gate, inputs))
    return judge_io.judge(module, judge_io.parse_manifest(jsonio.read_bytes(path)))


def run(g, module, inputs, driver=None, gate=None):
    """The result of `module` for `gate`, with the driver's metadata `driver` merged in (None: NOT_RUN)."""
    result, _ = judgement(g, module, inputs, gate)
    return judge_io.merged(result, driver)
