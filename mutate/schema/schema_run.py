#!/usr/bin/env python3
"""Run actions of the schema mutation engine (T124, T142, T143): test binaries in their `reach` and `kill` modes.
Python 3 stdlib only.

    schema_run.py reach --tool TOOL.PY --binary BIN --out F
        Run `BIN --seed 1 --rigor-mode reach ...` (schema_rt.c: the test once, in a child, no mutant active) and write
        {"record": {"rc", "timed_out", "results"}, "reached": [index, ...]}. The record is the one `tool.py linkrun`
        writes for an unmutated run (same normalisation), so it can be compared with the baseline's.
    schema_run.py kill-group --tool TOOL.PY [--stop-on assert|never] [--limit-hands-over|--limit-final] --mutants F
                             [--table F]...
                             [--prior F] --test NAME BIN REACH [--test NAME BIN REACH]... --out F --timing F
        One batch of mutants against one group of tests (T142), the shape of v1's `tool.py linkrun-batch`. `--mutants`
        is a JSON list of mutant ids, the tables (`schema.py generate`) say which of them are in a schema and under
        which index; the others are left to the caller (they get no runs here). The tests run in the order given.
        For each test, the binary is started once (schema_rt.c, mode `kill`) with the mutants that are still open: it
        runs itself unmutated (the baseline of this action: the sites the test executes, and the CPU and wall time
        that fix the limits), then every open mutant the test reaches, each in a forked child. OUT gets
            {"runs": {id: {test: run}}, "killed": {id: test}, "handed": {id: test}, "limited": {id: test},
             "state": {id: S}, "baseline": {test: record}}
        where a run is the record `tool.py linkrun` writes ({"rc", "timed_out", "results"}), {"unreached": true} (the
        test does not execute the mutated site, so the run was not made: it would be the baseline's), or
        {"killed_by": TEST} (or {"left_to_v1": TEST}, {"limit_by": TEST}, below).
        Stop at the first kill, with v1's meaning (T121): once a run of the mutant failed a check (`tool.stop_kill`:
        rc 1 and a failed-check line; with `--stop-on never` nothing counts) its later tests are not run and get
        {"killed_by": TEST}. A crash or a timeout does not stop. `--prior` is the OUT of the group before for the
        same batch: a mutant it lists under "killed" gets {"killed_by": ...} for every test here. A test no open
        mutant needs is not started at all (no baseline entry for it): that is a test with no open mutant left, and a
        test whose REACH file (the OUT of `reach` for that binary) holds the site of none of the open mutants, which
        are then all {"unreached": true} by that run instead of by a baseline of this action. A skipped run is never
        a pass.
        `--limit-hands-over` (the rule gives it when every mutant without a failed check goes through the v1 path
        anyway, `confirm = "crashes"`): a mutant with a run that was stopped at a limit is not run again by the
        schema; its later tests get {"left_to_v1": TEST}, in the groups after this one too ("handed" in OUT). The
        v1 path makes all of its runs, so no class depends on the runs left out here; what is saved is one limit per
        further test of a mutant that hangs.
        `--limit-final` (T143, `confirm = "limit-final"`, the default; owner decision 2026-11-28): a run stopped at a
        limit is final. The mutant is not run again; its later tests get {"limit_by": TEST}, in the groups after this
        one too ("limited" in OUT), and the rule does not send it through the v1 path: the report classes it
        `killed-limit`. A `limit_by` run is never a pass: `collect` accepts it only after a run of that very mutant in
        TEST that was stopped at a limit.
        "state" sums up the runs so far, the groups before included: "assert" (a run failed a check), else "limit" (a
        run was stopped at a limit), else "crash" (a run did not pass: a crash, a failure that is not a check), else
        "pass". The rule only uses it to choose the mutants that go through the v1 path; the report classifies from
        the records themselves.
        TIMING (never read by another action; wall and CPU times are not part of any record) gets the times of every
        run made, for measurements.
    Both commands fail if a process they started is still alive when the binary has returned (the runtime kills and
    reaps the whole tree of every mutant; this is the check that it did).

`TOOL.PY` is mutate/tool.py: its `normalise_*` and `stop_kill` functions are the single definition of what a stored
record is and of what stops a mutant's runs.
"""

import argparse
import ctypes
import importlib.util
import json
import os
import signal
import subprocess
import sys
import tempfile
import time

RUN_TIMEOUT_SECONDS = 180  # the reach run is the unmutated baseline: the same cap as v1's baseline runs
PR_SET_CHILD_SUBREAPER = 36


def load_tool(path):
    spec = importlib.util.spec_from_file_location("mutate_tool", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def read_json(path):
    with open(path, "rb") as handle:
        return json.loads(handle.read())


def write_json(path, obj):
    with open(path, "wb") as handle:
        handle.write((json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=True) + "\n").encode())


def record_of(tool, rc, timed_out, results_path):
    """The record `tool.link_and_run` would store for a run with this exit status and results file."""
    text = None
    if os.path.isfile(results_path):
        with open(results_path, "rb") as handle:
            text = handle.read().decode("utf-8", "replace")
    return {"rc": tool.normalise_rc(rc, timed_out), "timed_out": timed_out,
            "results": None if text is None else tool.normalise_results(text)}


def become_subreaper():
    """Orphans of what this process starts become its children, so `descendants` can find them."""
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0) != 0:
        sys.exit("schema_run.py: prctl(PR_SET_CHILD_SUBREAPER) failed: errno %d" % ctypes.get_errno())


def descendants():
    """The pids of every live process whose parent chain reaches this one (zombies included), from /proc."""
    parent = {}
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            with open("/proc/%s/stat" % name, "rb") as handle:
                text = handle.read().decode("ascii", "replace")
        except OSError:
            continue  # gone meanwhile
        parent[int(name)] = int(text[text.rindex(")") + 1:].split()[1])
    me, found = os.getpid(), set()
    grown = True
    while grown:
        grown = False
        for pid, ppid in parent.items():
            if pid not in found and (ppid == me or ppid in found):
                found.add(pid)
                grown = True
    return sorted(found)


def kill_leftovers():
    """Kill and reap every descendant; the number that had to be killed (0 when the runtime did its job)."""
    left = descendants()
    count, deadline = len(left), time.monotonic() + 30
    while left and time.monotonic() < deadline:
        for pid in left:
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        try:
            while os.waitpid(-1, os.WNOHANG)[0] != 0:
                pass
        except ChildProcessError:
            pass
        time.sleep(0.01)
        left = descendants()
    return count if not left else -1


def run_group(command, limit):
    """Run COMMAND in its own session; (rc, timed_out). The whole group is killed at the limit. Afterwards no
    process it started may be alive: anything left is killed, and that is an error of the action."""
    process = subprocess.Popen(command, start_new_session=True, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        rc, timed_out = process.wait(timeout=limit), False
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait()
        rc, timed_out = -signal.SIGKILL, True
    left = kill_leftovers()
    if left != 0 and not timed_out:
        sys.exit("schema_run.py: %s process(es) outlived %s" % ("some" if left < 0 else left, os.path.basename(command[0])))
    return rc, timed_out


def read_status(path):
    """{name: None (unreached) or (rc, timed_out kind, wall ms, cpu ms)} of a status file of the runtime."""
    found = {}
    with open(path, encoding="ascii") as handle:
        for line in handle.read().splitlines():
            words = line.split(" ")
            if words[0] in found:
                sys.exit("schema_run.py: two status lines for %s" % words[0])
            if words[1:] == ["unreached"]:
                found[words[0]] = None
            elif len(words) == 5:
                found[words[0]] = tuple(int(word) for word in words[1:])
            else:
                sys.exit("schema_run.py: bad status line %r" % line)
    return found


def cmd_reach(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    for name in ("tool", "binary", "out"):
        parser.add_argument("--" + name, required=True)
    args = parser.parse_args(argv)
    tool = load_tool(args.tool)
    become_subreaper()
    with tempfile.TemporaryDirectory(prefix="reach-") as scratch:
        reach = os.path.join(scratch, "reach.txt")
        rc, timed_out = run_group([args.binary, "--seed", "1", "--rigor-mode", "reach", "--rigor-reach", reach,
                                   "--rigor-dir", scratch], 2 * RUN_TIMEOUT_SECONDS)
        if rc != 0 or timed_out:
            sys.exit("schema_run.py: the reach run of %s failed (rc %d, timed out %s): is it linked with the runtime?"
                     % (args.binary, rc, timed_out))
        status = read_status(os.path.join(scratch, "status.txt"))
        if set(status) != {"baseline"} or status["baseline"] is None:
            sys.exit("schema_run.py: bad status of the reach run: %r" % sorted(status))
        with open(reach, encoding="ascii") as handle:
            reached = sorted(int(line) for line in handle.read().split())
        mrc, kind = status["baseline"][:2]
        record = record_of(tool, mrc, kind != 0, os.path.join(scratch, "baseline.res"))
    write_json(args.out, {"record": record, "reached": reached})


def run_test(tool, binary, wanted):
    """Start BINARY once for the mutants WANTED ([(index, id)]): ({id: run}, the baseline record, the times)."""
    with tempfile.TemporaryDirectory(prefix="kill-") as scratch:
        listing = os.path.join(scratch, "list.txt")
        with open(listing, "w", encoding="ascii") as handle:
            handle.write("".join("%d %s\n" % pair for pair in wanted))
        # The binary kills a mutant at its own limits; this cap only bounds a binary that stopped working.
        cap = RUN_TIMEOUT_SECONDS * (len(wanted) + 2)
        started = time.monotonic()
        rc, timed_out = run_group([binary, "--seed", "1", "--rigor-mode", "kill", "--rigor-list", listing,
                                   "--rigor-dir", scratch], cap)
        if rc != 0 or timed_out:
            sys.exit("schema_run.py: the kill run of %s failed (rc %d, timed out %s)" % (binary, rc, timed_out))
        status = read_status(os.path.join(scratch, "status.txt"))
        if set(status) != {"baseline"} | {mid for _, mid in wanted} or status["baseline"] is None:
            sys.exit("schema_run.py: the runtime lost or invented a mutant: %r" % sorted(status))
        runs, times = {}, {"binary_wall_ms": int((time.monotonic() - started) * 1000), "runs": {}}
        for name, state in status.items():
            if state is None:
                runs[name] = {"unreached": True}
                continue
            mrc, kind, wall, cpu = state
            runs[name] = record_of(tool, mrc, kind != 0, os.path.join(scratch, name + ".res"))
            times["runs"][name] = {"wall_ms": wall, "cpu_ms": cpu, "timed_out": kind}
    base = runs.pop("baseline")
    return runs, base, times


def schema_index(tables):
    """{mutant id: index} of the tables of `schema.py generate`."""
    index = {}
    for path in tables:
        for entry in read_json(path)["entries"]:
            if entry["id"] in index:
                sys.exit("schema_run.py: mutant %s is in two tables" % entry["id"])
            index[entry["id"]] = entry["index"]
    return index


def run_state(tool, run):
    """'assert' | 'limit' | 'crash' | 'pass' for one run made: what it adds to the mutant's state."""
    if tool.stop_kill(run):
        return "assert"
    if run["timed_out"]:
        return "limit"
    return "pass" if run["rc"] == 0 and run["results"] else "crash"


def kill_group(tool, stop, mutants, index, tests, prior, hand_over=False, final=False):
    """The body of `kill-group` (see the module text). MUTANTS: ids in order; TESTS: [(name, binary, the set of
    indices its reach run executed)]; PRIOR: the OUT of the group before ({} for the first). HAND_OVER and FINAL:
    what a run stopped at a limit does (`--limit-hands-over`, `--limit-final`). Returns (out, timing)."""
    if hand_over and final:
        sys.exit("schema_run.py: --limit-hands-over and --limit-final exclude each other")
    rank = ("pass", "crash", "limit", "assert")
    mine = [mid for mid in mutants if mid in index]
    killed = {mid: test for mid, test in prior.get("killed", {}).items() if mid in mine and stop == "assert"}
    handed = {mid: test for mid, test in prior.get("handed", {}).items() if mid in mine and hand_over}
    limited = {mid: test for mid, test in prior.get("limited", {}).items() if mid in mine and final}
    state = {mid: prior.get("state", {}).get(mid, "pass") for mid in mine}
    runs, baseline, timing = {mid: {} for mid in mine}, {}, {}
    for name, binary, reached in tests:
        wanted = [(index[mid], mid) for mid in mine if mid not in killed and mid not in handed and mid not in limited]
        made = {mid: {"unreached": True} for _, mid in wanted}
        if any(number in reached for number, _ in wanted):
            made, baseline[name], timing[name] = run_test(tool, binary, wanted)
        for mid in mine:
            if mid not in made:
                runs[mid][name] = ({"killed_by": killed[mid]} if mid in killed else
                                   {"left_to_v1": handed[mid]} if mid in handed else {"limit_by": limited[mid]})
                continue
            runs[mid][name] = made[mid]
            if "unreached" in made[mid]:
                continue
            state[mid] = max(state[mid], run_state(tool, made[mid]), key=rank.index)
            if stop == "assert" and tool.stop_kill(made[mid]):
                killed[mid] = name
            elif hand_over and made[mid]["timed_out"]:
                handed[mid] = name
            elif final and made[mid]["timed_out"]:
                limited[mid] = name
    return {"runs": runs, "killed": killed, "handed": handed, "limited": limited, "state": state,
            "baseline": baseline}, timing


def cmd_kill_group(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    for name in ("tool", "mutants", "out", "timing"):
        parser.add_argument("--" + name, required=True)
    parser.add_argument("--stop-on", choices=("assert", "never"), default="assert")
    parser.add_argument("--limit-hands-over", action="store_true")
    parser.add_argument("--limit-final", action="store_true")
    parser.add_argument("--table", action="append", default=[])
    parser.add_argument("--prior")
    parser.add_argument("--test", nargs=3, action="append", default=[], metavar=("NAME", "BINARY", "REACH"))
    args = parser.parse_args(argv)
    if not args.test or len({name for name, _, _ in args.test}) != len(args.test):
        sys.exit("schema_run.py: distinct --test names are needed")
    tool = load_tool(args.tool)
    become_subreaper()
    mutants = read_json(args.mutants)
    if len(set(mutants)) != len(mutants):
        sys.exit("schema_run.py: a mutant is listed twice")
    prior = read_json(args.prior) if args.prior else {}
    tests = [(name, binary, set(read_json(reach)["reached"])) for name, binary, reach in args.test]
    out, timing = kill_group(tool, args.stop_on, mutants, schema_index(args.table), tests, prior, args.limit_hands_over,
                             args.limit_final)
    write_json(args.out, out)
    write_json(args.timing, timing)


COMMANDS = {"reach": cmd_reach, "kill-group": cmd_kill_group}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in COMMANDS:
        sys.exit("usage: schema_run.py {%s} ..." % "|".join(COMMANDS))
    COMMANDS[sys.argv[1]](sys.argv[2:])
