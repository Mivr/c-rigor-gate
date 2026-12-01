#!/usr/bin/env python3
"""Which canaries a change can affect (#351). Stdlib only; run as `python3 -I tools/affected_canaries.py ...`.

    tools/affected_canaries.py [--repo DIR] BASE HEAD          the canary ids to grade, one per line
    tools/affected_canaries.py [--repo DIR] --why BASE HEAD    every canary: `run` or `skip`, its id and the reason
    tools/affected_canaries.py [--repo DIR] --check            the map and the pack agree (docs/validation.md)

A selection reads both maps as they are at BASE, never the head's (docs/validation.md).
"""

import argparse
import importlib.util
import json
import os
import subprocess
import sys
import tomllib
from typing import NamedTuple

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
MAP_FILE = os.path.join(HERE, "affected_canaries.toml")
SELFTEST_MAP = "tools/affected.toml"
CANARY_MAP = "tools/affected_canaries.toml"
PACK = "canaries"
WHOLE = "all"
EXPECT_GATE_KEYS = ("fail", "not_run", "contains")
GUARDED = ("tools/affected*", "tools/validate.sh", "canaries/runner.py", "selftest/canaries.sh")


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


class GitError(Exception):
    pass


def known_gates(repo=ROOT):
    with open(os.path.join(repo, "gate", "order.txt"), encoding="utf-8") as handle:
        return [line.strip() for line in handle if line.strip()]


def load_pack(repo=ROOT):
    directory = os.path.join(repo, PACK)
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
        return map_from_data(tomllib.load(handle))


def map_from_data(data):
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


def git(repo, args):
    done = subprocess.run(["git", "-C", repo] + args, capture_output=True, check=False)
    if done.returncode != 0:
        raise GitError("git %s: %s" % (" ".join(args), done.stderr.decode(errors="replace").strip()))
    return done.stdout


def changed_paths(repo, base, head):
    out = git(repo, ["diff", "--name-only", "--no-renames", "-z", base, head, "--"])
    return [p.decode("utf-8", "surrogateescape") for p in out.split(b"\0") if p]


def map_at(repo, rev, path):
    try:
        return tomllib.loads(git(repo, ["show", "%s:%s" % (rev, path)]).decode("utf-8"))
    except GitError:
        return None


def base_maps(repo, base):
    selftest_data, canary_data = map_at(repo, base, SELFTEST_MAP), map_at(repo, base, CANARY_MAP)
    if selftest_data is None or canary_data is None:
        return None
    return affected.rules_from_data(selftest_data), map_from_data(canary_data)


def guarded(paths):
    patterns = [affected.glob_regex(glob) for glob in GUARDED]
    return [path for path in paths if any(p.match(path) for p in patterns)]


def whole_pack(pack, reason):
    return {cid: "control" if expect.get("control") else reason for cid, expect in pack.items()}


def plan(repo, base, head, pack):
    paths = changed_paths(repo, base, head)
    touched = guarded(paths)
    if touched:
        return whole_pack(pack, "%s: changes the selection itself (whole pack)" % touched[0])
    maps = base_maps(repo, base)
    if maps is None:
        return whole_pack(pack, "no %s or %s at the merge base (fail closed)" % (SELFTEST_MAP, CANARY_MAP))
    return select(paths, maps[0], maps[1], pack)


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


def run_check(repo, pack):
    bad = problems(pack, load_map(), known_gates(repo))
    for line in bad:
        print(line)
    if bad:
        sys.stderr.write("affected_canaries.py: %d problem(s)\n" % len(bad))
        return 1
    print("affected_canaries.py: %d canaries, each names a known gate or always runs" % len(pack))
    return 0


def run_select(repo, base, head, why, pack):
    reasons = plan(repo, base, head, pack)
    lines = plan_lines(reasons, pack) if why else [cid for cid in pack if cid in reasons]
    for line in lines:
        print(line)
    return 0


def arguments(argv):
    parser = argparse.ArgumentParser(prog="affected_canaries.py", description="which canaries a change can affect")
    parser.add_argument("--why", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--repo", default=ROOT)
    parser.add_argument("revisions", nargs="*", metavar="BASE HEAD")
    args = parser.parse_args(argv)
    if args.check != (not args.revisions) or (args.revisions and len(args.revisions) != 2) or (args.check and args.why):
        parser.error("use [--why] BASE HEAD, or --check")
    return args


def main(argv):
    args = arguments(argv)
    try:
        pack = load_pack(args.repo)
        if args.check:
            return run_check(args.repo, pack)
        return run_select(args.repo, args.revisions[0], args.revisions[1], args.why, pack)
    except (OSError, ValueError, GitError, UnicodeDecodeError, tomllib.TOMLDecodeError, json.JSONDecodeError) as err:
        sys.stderr.write("affected_canaries.py: %s\n" % err)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
