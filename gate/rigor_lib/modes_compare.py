"""The comparison of gate `mode-divergence` (T023, T138; `rigor facts --modes RELEASE_DIR SAN_DIR`): every semantic
item of a unit (pragma, attribute, line directive, watched identifier incl. asm/builtins/macro directives, called
function) present in one mode and not in the other is a finding `mode-divergent-code`, with the mode that has it, the
file, the line and the item. Symbol facts are not compared: the san object legitimately differs.

A directory holds `<name>.json` (the facts file) and `<name>.calls.json` (facts_modes `scan`) for each target. A
missing partner, a label mismatch, a target or a unit in one mode only, an unreadable or malformed file is exit 2,
never a pass. Gate-owned `c_third_party` facts are not compared. This half imports the library normally; the scan
half (facts_modes.py) runs inside a Buck2 action and loads `cscan` by path, which a judge closure refuses (#372).
"""

import os

from rigor_lib import facts_data, jsonio
from rigor_lib.errors import InternalError
from rigor_lib.findings import GateResult, finding

GATE_ID = "mode-divergence"
SCHEMA = 1
CALLS_SUFFIX = ".calls.json"


def _load_calls(path, label):
    def bad(why):
        raise InternalError("%s: %s" % (path, why))

    try:
        doc = jsonio.strict_loads(jsonio.read_bytes(path))
    except ValueError as exc:
        raise InternalError("%s: not valid JSON: %s" % (path, exc)) from exc
    if not isinstance(doc, dict) or set(doc) != {"schema", "label", "units"}:
        bad("calls file must be an object with exactly schema, label, units")
    if type(doc["schema"]) is not int or doc["schema"] != SCHEMA:
        bad("unsupported schema")
    if doc["label"] != label:
        bad("calls file is for %r, its facts are for %r" % (doc["label"], label))
    if not isinstance(doc["units"], list):
        bad("units must be a list")
    units = {}
    for unit in doc["units"]:
        if not isinstance(unit, dict) or set(unit) != {"name", "calls"} or not isinstance(unit["name"], str) \
                or not isinstance(unit["calls"], list) or unit["name"] in units:
            bad("malformed unit")
        calls = set()
        for call in unit["calls"]:
            if not isinstance(call, dict) or set(call) != {"name", "file", "line"} \
                    or not isinstance(call["name"], str) or not isinstance(call["file"], str) \
                    or type(call["line"]) is not int or call["line"] < 0:
                bad("malformed call")
            calls.add(("call", call["name"], call["file"], call["line"]))
        units[unit["name"]] = calls
    return units


def load_mode_dir(directory):
    """label -> (kind, {unit name -> set of (kind, item, file, line)}) of one mode's directory."""
    if not os.path.isdir(directory):
        raise InternalError("modes path is not a directory: %s" % directory)
    names = sorted(os.listdir(directory))
    result, calls_files = {}, {}
    for name in names:
        full = os.path.join(directory, name)
        if not name.endswith(".json") or not os.path.isfile(full) or os.path.islink(full):
            raise InternalError("%s: not a facts file (only regular *.json files belong here)" % full)
        if name.endswith(CALLS_SUFFIX):
            calls_files[name[:-len(CALLS_SUFFIX)]] = full
            continue
        facts = facts_data.parse_facts(full, jsonio.read_bytes(full))
        if facts.label in result:
            raise InternalError("%s: second facts file for %s" % (full, facts.label))
        result[facts.label] = (name[:-len(".json")], facts)
    if not result:
        raise InternalError("no facts in %s" % directory)
    if {stem for stem, _ in result.values()} != set(calls_files):
        raise InternalError("%s: every facts file needs exactly one %s partner" % (directory, CALLS_SUFFIX))
    loaded = {}
    for label, (stem, facts) in result.items():
        if facts.kind == "c_third_party":
            continue
        calls = _load_calls(calls_files[stem], label)
        units = {}
        for unit in facts.units:
            items = set()
            items.update(("pragma", text, file, line) for file, line, text in unit.pragmas)
            items.update(("attribute", name, file, line) for name, file, line in unit.attributes)
            items.update(("identifier", name, file, line) for name, file, line in unit.identifiers)
            items.update(("line-directive", name, file, line) for name, file, line in unit.line_directives)
            if unit.name not in calls:
                raise InternalError("%s: no calls entry for unit %s" % (label, unit.name))
            items.update(calls.pop(unit.name))
            units[unit.name] = items
        if calls:
            raise InternalError("%s: calls for units the facts do not have: %s" % (label, sorted(calls)))
        loaded[label] = units
    return loaded


def compare(release, san, mode="san"):
    """Findings for two `load_mode_dir` results (`san` is the directory of the mode named `mode`: san, msan or tsan);
    anything that does not line up is InternalError."""
    if set(release) != set(san):
        raise InternalError("targets in one mode only: %s" % sorted(set(release) ^ set(san)))
    found = []
    for label in sorted(release):
        if set(release[label]) != set(san[label]):
            raise InternalError("%s: units in one mode only: %s"
                                % (label, sorted(set(release[label]) ^ set(san[label]))))
        for unit in sorted(release[label]):
            for mode, only in (("release", release[label][unit] - san[label][unit]),
                               (mode, san[label][unit] - release[label][unit])):
                for kind, item, file, line in sorted(only):
                    found.append(finding("mode-divergent-code", target=label, unit=unit, only_in=mode,
                                         item_kind=kind, item=item, file=file, line=line))
    return found


def run(args):
    """`args.modes`: the release and the other mode's directory; `args.mode_name` (default `san`) names the other."""
    return run_dirs(args.modes[0], args.modes[1], getattr(args, "mode_name", "san"))


def run_dirs(release_dir, other_dir, mode="san"):
    """The result of comparing the release directory with the directory of the mode named `mode`."""
    release = load_mode_dir(release_dir)
    other = load_mode_dir(other_dir)
    found = compare(release, other, mode)
    units = sum(len(units) for units in release.values())
    return GateResult(GATE_ID, found, {"targets": len(release), "units": units})
