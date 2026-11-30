#!/usr/bin/env python3
"""Which canaries a change can affect (#351). Stdlib only; run as `python3 -I tools/affected_canaries.py ...`.

    tools/affected_canaries.py BASE HEAD          the canary ids to grade, one per line
    tools/affected_canaries.py --why BASE HEAD    every canary: `run` or `skip`, its id and the reason
    tools/affected_canaries.py --check            the map and the pack agree (docs/validation.md)
"""

import importlib.util
import json
import os
import sys
import tomllib
from typing import NamedTuple

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
MAP_FILE = os.path.join(HERE, "affected_canaries.toml")
PACK_DIR = os.path.join(ROOT, "canaries")
GATE_ORDER = os.path.join(ROOT, "gate", "order.txt")
PACK = "canaries"
WHOLE = "all"
EXPECT_GATE_KEYS = ("fail", "not_run", "contains")


def load_affected():
    spec = importlib.util.spec_from_file_location("affected", os.path.join(HERE, "affected.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


affected = load_affected()


class Scope(NamedTuple):
    whole: bool
    gates: frozenset
    ids: frozenset
    reason: str


class CanaryMap(NamedTuple):
    smoke: tuple
    rules: list


def known_gates(path=GATE_ORDER):
    with open(path, encoding="utf-8") as handle:
        return [line.strip() for line in handle if line.strip()]


def load_pack(directory=PACK_DIR):
    pack = {}
    for name in sorted(os.listdir(directory)):
        path = os.path.join(directory, name, "expect.json")
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as handle:
                pack[name] = json.load(handle)
    return pack


def gates_of(expect):
    named = set()
    for key in EXPECT_GATE_KEYS:
        named.update(expect.get(key, ()))
    return frozenset(named)


def map_rule(entry):
    if set(entry) != {"glob", "gates"} or not entry["gates"]:
        raise ValueError("rule needs exactly glob and a non-empty gates list: %r" % (entry,))
    return entry["glob"], affected.glob_regex(entry["glob"]), frozenset(entry["gates"])


def load_map(path=MAP_FILE):
    with open(path, "rb") as handle:
        data = tomllib.load(handle)
    if set(data) - {"smoke", "rule"}:
        raise ValueError("unknown keys %s" % sorted(set(data) - {"smoke", "rule"}))
    return CanaryMap(tuple(data.get("smoke", ())), [map_rule(entry) for entry in data.get("rule", [])])


def whole(reason):
    return Scope(True, frozenset(), frozenset(), reason)


def own_canary(path, pack):
    parts = path.split("/")
    if len(parts) > 2 and parts[0] == PACK and parts[1] in pack:
        return parts[1]
    return None


def canary_scope(path, canary_map, pack):
    own = own_canary(path, pack)
    if own is not None:
        return Scope(False, frozenset(), frozenset({own}), "%s: its own canary" % path)
    rule = affected.match_rule(canary_map.rules, path)
    if rule is None:
        return whole("%s: no rule in tools/affected_canaries.toml (fail closed)" % path)
    if WHOLE in rule[2]:
        return whole("%s: rule %s selects the whole pack" % (path, rule[0]))
    return Scope(False, rule[2], frozenset(), "%s: gates %s" % (path, ",".join(sorted(rule[2]))))


def path_scope(path, selftest_rules, canary_map, pack):
    rule = affected.match_rule(selftest_rules, path)
    if rule is None:
        return whole("%s: no rule in tools/affected.toml (fail closed)" % path)
    if rule[2] >= frozenset(affected.ALL):
        return whole("%s: affected.toml rule %s selects all" % (path, rule[0]))
    if PACK not in rule[2]:
        return None
    return canary_scope(path, canary_map, pack)


def hits(scope, canary_id, expect):
    return scope.whole or canary_id in scope.ids or bool(scope.gates & gates_of(expect))


def always(canary_map, pack):
    reasons = {cid: "control" for cid, expect in pack.items() if expect.get("control")}
    for cid in canary_map.smoke:
        reasons.setdefault(cid, "smoke")
    return reasons


def select(paths, selftest_rules, canary_map, pack):
    reasons = always(canary_map, pack)
    for path in paths:
        scope = path_scope(path, selftest_rules, canary_map, pack)
        if scope is None:
            continue
        for cid, expect in pack.items():
            if cid not in reasons and hits(scope, cid, expect):
                reasons[cid] = scope.reason
    return reasons


def unnamed_gates(pack, canary_map, gates):
    known = set(gates)
    bad = []
    for cid, expect in pack.items():
        bad += ["canary %s names gate %s" % (cid, g) for g in sorted(gates_of(expect) - known)]
    for glob, _, named in canary_map.rules:
        bad += ["rule %s names gate %s" % (glob, g) for g in sorted(named - known - {WHOLE})]
    return bad


def gateless(pack, canary_map):
    always_run = always(canary_map, pack)
    return ["canary %s names no gate and is neither control nor smoke" % cid
            for cid, expect in pack.items() if cid not in always_run and not gates_of(expect)]


def unknown_smoke(pack, canary_map):
    return ["smoke canary %s does not exist" % cid for cid in canary_map.smoke if cid not in pack]


def problems(pack, canary_map, gates):
    return unknown_smoke(pack, canary_map) + gateless(pack, canary_map) + unnamed_gates(pack, canary_map, gates)


def plan_lines(reasons, pack):
    lines = []
    for cid in pack:
        verdict = ("run", reasons[cid]) if cid in reasons else ("skip", "no changed path affects it")
        lines.append("%s\t%s\t%s" % (verdict[0], cid, verdict[1]))
    return lines


def run_check(pack, canary_map):
    bad = problems(pack, canary_map, known_gates())
    for line in bad:
        print(line)
    if bad:
        sys.stderr.write("affected_canaries.py: %d problem(s)\n" % len(bad))
        return 1
    print("affected_canaries.py: %d canaries, each names a known gate or always runs" % len(pack))
    return 0


def run_select(base, head, why, maps, pack):
    selftest_rules, canary_map = maps
    reasons = select(affected.changed_paths(base, head), selftest_rules, canary_map, pack)
    lines = plan_lines(reasons, pack) if why else [cid for cid in pack if cid in reasons]
    for line in lines:
        print(line)
    return 0


def main(argv):
    flags = {a for a in argv if a in ("--why", "--check")}
    rest = [a for a in argv if a not in flags]
    try:
        maps, pack = (affected.load_rules(), load_map()), load_pack()
    except (OSError, ValueError, tomllib.TOMLDecodeError, json.JSONDecodeError) as err:
        sys.stderr.write("affected_canaries.py: %s\n" % err)
        return 2
    if flags == {"--check"} and not rest:
        return run_check(pack, maps[1])
    if "--check" in flags or len(rest) != 2:
        sys.stderr.write("usage: affected_canaries.py [--why] BASE HEAD | --check\n")
        return 2
    return run_select(rest[0], rest[1], "--why" in flags, maps, pack)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
