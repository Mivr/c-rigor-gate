#!/usr/bin/env python3
"""Build-action helpers for `c_mutants` (rules/mutate.bzl). Python 3 stdlib only.

    tool.py compile --spec SPEC --src SRC --src-out F --obj F --info F -- <compiler command>
        Write SRC with the spec's replacement applied to F, compile it (`-c F -o OBJ` appended) and
        write INFO = {"status": "ok", "hash": sha256 of the object} or {"status": "unviable", ...}
        when the compiler rejects it. A compiler crash or a spec that does not match SRC is an error.
    tool.py compile-batch --specs SPECS [--item SRC ID OBJ INFO]... --strict|--lenient -- <compiler command>
        The same for a batch of mutants (T064; of one or more sources): SPECS = {"mutants": [{"id", "begin", "end",
        "original", "replacement"}, ...]}; each `--item` names the source and a mutant of it and where its object
        and INFO go.
        Every mutant is compiled on its own, in its own scratch directory, and a mutant the compiler rejects is
        `unviable` without touching the others. A compiler crash, or a spec that does not match SRC, fails the batch.
    tool.py hash --obj OBJ --out F
        INFO for an object compiled elsewhere.
    tool.py linkrun --out F -- <link command>
        Link (`-o BIN` appended), run `BIN --seed 1 --out RESULTS`, write
        {"rc": N, "timed_out": B, "results": the normalised JSON Lines text or null}. A failed link is an
        error (never a verdict). What is stored is a deterministic function of the verdict: see `normalise_*`.
    tool.py linkrun-batch [--stop-on assert|never] [--baseline N OBJ1..OBJN] --test NAME N TOBJ1..TOBJN [--test ...]...
                          [--item N OUT OBJ1..OBJN [--prior F]]... -- <link command containing @TEST_OBJECTS@ and @MUTANT_OBJECTS@>
        The same for a batch of mutants (T064) and a group of tests (T121): for each item and each test, in the
        order of the `--test` options, the command is run with `@TEST_OBJECTS@` replaced by the test's objects and
        `@MUTANT_OBJECTS@` by the N objects OBJ1..OBJN (the objects of the mutant's link, in link order). OUT gets
        {"runs": {test: record}}, the record being the one `linkrun` writes. One fresh process and one scratch
        directory per run, one after another; a crash or timeout of one run is only its own record. A failed link
        fails the batch.
        Adaptive limit (T122, T141): with `--baseline` (the objects of the unmutated link, in link order) each test
        binary is first run unmutated, once per action and only if a mutant needs it, and a mutant's run of that binary
        is a timeout (`timed_out`, rc -9, results null) once its process tree has used more than
        clamp(20 x the CPU time of that run, 0.5 s, 180 s) of CPU, or, the backstop for a run that blocks instead of
        spinning, after clamp(20 x the wall time of that run, 5 s, 180 s) (the limit of T122, unchanged); a baseline
        that timed out keeps 180 s of wall time and no CPU limit. Without `--baseline` the limit is 180 s of wall time.
        CPU and wall times are never stored.
        No run leaves a process (T141): for the time of a run the tool is a child subreaper, and it kills and reaps
        whatever the binary started before the run counts as over (see `run_binary`).
        Stop at the first kill (T121): once a run of the mutant failed a check (`stop_kill`: rc 1 and a failed-check
        line; with `--stop-on never` nothing counts) its later runs are not made: they get {"killed_by": TEST} with
        the first killing test. A mutant whose `--prior` file (the group before, same mutant) already holds a kill
        gets {"killed_by": ...} for every test of this group, naming the same test. A skipped run is never a pass:
        `rigor mutants` accepts it only after a run of that very mutant that it judges a failed check itself.
    tool.py collect --manifest M --out F
        Merge the per-mutant files named by the manifest into one report. A mutant whose -O2 object equals
        the baseline's or an earlier mutant's also carries `compile.o0`, the result of compiling it again
        at -O0 (the compile command is the same with `-O0` appended); every source carries `baseline_o0`.
"""

import argparse
import collections
import ctypes
import hashlib
import json
import math
import os
import re
import resource
import select
import signal
import subprocess
import sys
import tempfile
import time

RUN_TIMEOUT_SECONDS = 180  # the most a whole test binary may run (ctest itself kills one test after 10 s)
# T122, T141: a mutant's run of a test binary may use TIMEOUT_FACTOR x the CPU time of that binary's unmutated run, but
# at least CPU_MIN_SECONDS and at most RUN_TIMEOUT_SECONDS of CPU (the whole process tree, every thread). CPU time,
# not wall time: a loaded machine stretches the wall time of a healthy run, not what it computes.
# The wall-clock backstop, for a run that sleeps or blocks instead of spinning, is the limit of T122 as it was:
# TIMEOUT_FACTOR x the wall time of the unmutated run, at least TIMEOUT_MIN_SECONDS, at most RUN_TIMEOUT_SECONDS. It
# stays under the 10 s of ctest's own per-test timeout, so a hang is the tool's timeout record whatever the load.
# A baseline that timed out keeps RUN_TIMEOUT_SECONDS of wall time and gets no CPU limit.
TIMEOUT_FACTOR = 20
CPU_MIN_SECONDS = 0.5
TIMEOUT_MIN_SECONDS = 5
POLL_MIN_SECONDS = 0.05    # the CPU time of a running tree is read from /proc at most this often ...
POLL_MAX_SECONDS = 1.0     # ... and at least this often
REAP_SECONDS = 30          # killing and reaping what a run left may take this long before the tool gives up (an error)
REAP_POLL_SECONDS = 0.001
PR_SET_CHILD_SUBREAPER = 36   # <linux/prctl.h>
LIBC = ctypes.CDLL(None, use_errno=True)
# cpu: the most CPU seconds the process tree of a run may use (math.inf: no limit); wall: the most seconds it may last.
Limit = collections.namedtuple("Limit", "cpu wall")
UNMEASURED = Limit(math.inf, RUN_TIMEOUT_SECONDS)
# One run of a test binary: its exit status, whether it went over its Limit, the CPU seconds its whole process tree
# used and the seconds it lasted. Only the first two reach a record.
Run = collections.namedtuple("Run", "rc timed_out cpu wall")
DETAIL_CHARACTERS = 600
ANSI = re.compile(r"\x1b\[[0-9;]*m")
# `rigor mutants` calls a failed test "killed by an assert" when its reason starts like this (the counts and the
# detail after it come from the program under test, and from garbage when a mutant reads uninitialised memory).
CHECK_FAILURE = re.compile(r"[0-9]+ of [0-9]+ checks failed; first: ")
NORMAL_CHECK_FAILURE = "0 of 0 checks failed; first: (not stored)"
NUMBER = re.compile(r"(?:0[xX][0-9a-fA-F]+|[0-9]+)")
UNPARSABLE_LINE = "!"
OBJECT_SLOT = "@MUTANT_OBJECTS@"  # where `linkrun-batch` puts the objects of the mutant it runs
TEST_SLOT = "@TEST_OBJECTS@"      # ... and those of the test


def canonical(obj):
    return (json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=True) + "\n").encode()


def write_json(path, obj):
    with open(path, "wb") as handle:
        handle.write(canonical(obj))


def read_json(path):
    with open(path, "rb") as handle:
        return json.loads(handle.read())


def sha256_file(path):
    with open(path, "rb") as handle:
        return hashlib.sha256(handle.read()).hexdigest()


def split_command(argv):
    if "--" not in argv:
        sys.exit("tool.py: missing `--` and a command")
    index = argv.index("--")
    return argv[:index], argv[index + 1:]


def compile_mutant(spec, data, command, src_out, obj, info, strict):
    """Write the mutated copy of the source to SRC_OUT, compile it to OBJ and write INFO."""
    begin, end = spec["begin"], spec["end"]
    if data[begin:end] != spec["original"].encode("latin-1"):
        sys.exit("tool.py: the source no longer matches the mutant list at [%d, %d)" % (begin, end))
    mutated = data[:begin] + spec["replacement"].encode("latin-1") + data[end:]
    with open(src_out, "wb") as handle:
        handle.write(mutated)
    done = subprocess.run(command + ["-c", src_out, "-o", obj], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if done.returncode == 0:
        write_json(info, {"status": "ok", "hash": sha256_file(obj)})
        return
    if done.returncode < 0 or done.returncode > 1 or strict:
        sys.stderr.buffer.write(done.stderr)
        sys.exit("tool.py: the compiler failed with status %d" % done.returncode)
    with open(obj, "wb"):
        pass  # a declared output must exist
    detail = ANSI.sub("", done.stderr.decode("utf-8", "replace"))
    detail = detail.replace(os.path.dirname(src_out) + os.sep, "")[:DETAIL_CHARACTERS]  # no scratch path in a record
    write_json(info, {"status": "unviable", "hash": "", "detail": detail})


def cmd_compile(argv):
    argv, command = split_command(argv)
    parser = argparse.ArgumentParser(allow_abbrev=False)
    for name in ("spec", "src", "src-out", "obj", "info"):
        parser.add_argument("--" + name, required=True)
    parser.add_argument("--strict", dest="strict", action="store_true")
    parser.add_argument("--lenient", dest="strict", action="store_false")
    args = parser.parse_args(argv)
    with open(args.src, "rb") as handle:
        data = handle.read()
    compile_mutant(read_json(args.spec), data, command, args.src_out, args.obj, args.info, args.strict)


def cmd_compile_batch(argv):
    argv, command = split_command(argv)
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--specs", required=True)
    parser.add_argument("--item", nargs=4, action="append", default=[], metavar=("SRC", "ID", "OBJ", "INFO"))
    parser.add_argument("--strict", dest="strict", action="store_true")
    parser.add_argument("--lenient", dest="strict", action="store_false")
    args = parser.parse_args(argv)
    specs = {spec["id"]: spec for spec in read_json(args.specs)["mutants"]}
    for src, mid, obj, info in args.item:
        if mid not in specs:
            sys.exit("tool.py: mutant %s is not in the batch specs" % mid)
        with open(src, "rb") as handle:
            data = handle.read()
        with tempfile.TemporaryDirectory(prefix="mutant-") as scratch:
            compile_mutant(specs[mid], data, command, os.path.join(scratch, os.path.basename(src)), obj, info,
                           args.strict)


def cmd_hash(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--obj", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    write_json(args.out, {"status": "ok", "hash": sha256_file(args.obj)})


def normalise_reason(reason):
    """A reason that depends only on the kind of failure and on the check that failed, never on values.

    A failed check ("N of M checks failed; first: file:line: CHECK_X(a, b): got != want") becomes the constant
    NORMAL_CHECK_FAILURE: the verdict code only asks whether the reason starts like a failed check. Which check
    failed first is not kept either, because when a mutant reads uninitialised memory it depends on the garbage
    (T067). Every other reason ("killed by signal 11", "timeout after 10 s", ...) keeps its words and loses its
    numbers. No reason is ever turned into, or out of, a check failure."""
    if CHECK_FAILURE.match(reason) is None:
        return NUMBER.sub("#", reason)
    return NORMAL_CHECK_FAILURE


def normalise_results(text):
    """The ctest JSON Lines of one mutant run without anything that comes from uninitialised memory:
    status and the test id are kept, `asserts` becomes 0 or 1 (the verdict code only asks for at least one),
    the reason is normalised. A line that is not one JSON object stays a line that does not parse."""
    lines = []
    for raw in text.split("\n"):
        if not raw:
            continue
        try:
            obj = json.loads(raw)
        except ValueError:
            lines.append(UNPARSABLE_LINE)
            continue
        if isinstance(obj, dict) and "id" in obj and isinstance(obj.get("asserts"), int) \
                and not isinstance(obj["asserts"], bool):
            obj["asserts"] = min(obj["asserts"], 1) if obj["asserts"] >= 0 else obj["asserts"]
            if isinstance(obj.get("reason"), str):
                obj["reason"] = normalise_reason(obj["reason"])
        lines.append(json.dumps(obj, sort_keys=True, separators=(",", ":"), ensure_ascii=True))
    return "".join(line + "\n" for line in lines)


def normalise_rc(rc, timed_out):
    """The exit status as far as it decides a verdict: 0 or 1 from the test binary, the timeout kill, or
    -1 for any other way of dying (which signal or status can depend on garbage)."""
    if timed_out:
        return -signal.SIGKILL
    return rc if rc in (0, 1) else -1


def adaptive_limit(baseline_cpu, baseline_wall, baseline_timed_out):
    """The Limit of a mutant's run of a binary whose unmutated run used BASELINE_CPU seconds of CPU and lasted
    BASELINE_WALL seconds."""
    if baseline_timed_out:
        return UNMEASURED
    return Limit(min(max(TIMEOUT_FACTOR * baseline_cpu, CPU_MIN_SECONDS), RUN_TIMEOUT_SECONDS),
                 min(max(TIMEOUT_FACTOR * baseline_wall, TIMEOUT_MIN_SECONDS), RUN_TIMEOUT_SECONDS))


def set_subreaper(on):
    """While ON, an orphaned descendant of this process becomes its child (prctl(2)) instead of init's: it cannot
    leave the process tree, whatever process group or session it puts itself in."""
    zero = ctypes.c_ulong(0)
    if LIBC.prctl(ctypes.c_int(PR_SET_CHILD_SUBREAPER), ctypes.c_ulong(1 if on else 0), zero, zero, zero) != 0:
        raise OSError(ctypes.get_errno(), "prctl(PR_SET_CHILD_SUBREAPER)")


def has_child():
    """Does this process have a child, running or not yet reaped? (Nothing is reaped by asking.)"""
    try:
        os.waitid(os.P_ALL, 0, os.WEXITED | os.WNOHANG | os.WNOWAIT)
    except ChildProcessError:
        return False
    return True


def tree_below(root):
    """{pid: CPU seconds} of every process below ROOT, from one pass over /proc. The seconds are the process's own
    (all threads) and those of the children it has reaped, so the sum is what the tree has used so far. The pass is
    not atomic: a process forked during it can be missing, and is there in the next one."""
    ticks = os.sysconf("SC_CLK_TCK")
    children, seconds = {}, {}
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            with open("/proc/%s/stat" % name, "rb") as handle:
                fields = handle.read().rsplit(b")", 1)[1].split()   # after "pid (comm)": state ppid pgrp session ...
            parent, used = int(fields[1]), sum(int(fields[index]) for index in (11, 12, 13, 14))
        except (OSError, IndexError, ValueError):
            continue   # it ended between the listing and the read
        children.setdefault(parent, []).append(int(name))
        seconds[int(name)] = used / ticks   # utime + stime + cutime + cstime
    below, queue = {}, [root]
    while queue:
        for pid in children.get(queue.pop(), ()):
            if pid not in below:
                below[pid] = seconds[pid]
                queue.append(pid)
    return below


def kill_tree():
    """Kill and reap every descendant of this process, which must be a child subreaper. Returns once it has no child
    left; every descendant, orphaned or not, is below it, so then nothing it started exists, not even as a zombie."""
    deadline = time.monotonic() + REAP_SECONDS
    while True:
        try:
            while os.waitpid(-1, os.WNOHANG)[0] != 0:
                pass
        except ChildProcessError:
            return
        if time.monotonic() > deadline:
            sys.exit("tool.py: processes of a test run are still there %d s after SIGKILL" % REAP_SECONDS)
        for pid in tree_below(os.getpid()):
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        time.sleep(REAP_POLL_SECONDS)


def open_pidfd(process):
    """A file descriptor that becomes readable when PROCESS has ended (pidfd_open(2), Linux 5.3, Python 3.9), or None
    where there is no such call or it fails: the caller then polls."""
    opener = getattr(os, "pidfd_open", None)
    if opener is None:
        return None
    try:
        return opener(process.pid)
    except OSError:
        return None


def wait_for(process, fd, seconds):
    """The exit status of PROCESS if it ends within SECONDS, else None. With FD (open_pidfd) the wait returns the
    moment the process ends; without, `Popen.wait(timeout)` polls with a sleep that grows to 50 ms, so it returns up
    to that long after the end. Either way the exit status is reaped by `Popen.wait`, and nothing else is decided here."""
    if fd is None:
        try:
            return process.wait(timeout=seconds)
        except subprocess.TimeoutExpired:
            return None
    readable, _, _ = select.select([fd], [], [], seconds)
    return process.wait() if readable else None


def run_binary(binary, results, limit=UNMEASURED):
    """Run a ctest binary under LIMIT; the Run. Before it returns, everything the binary started is killed and reaped:
    for the time of the run this process is a child subreaper, so the binary and all it starts stay below it, and
    the run is over when this process has no child left. That is why it must have none when the run starts (the tool
    has none: a link has ended by then); it is an error otherwise, and nobody else's process is ever touched.
    A run is over its CPU limit when its tree used more than the limit, whether a look at /proc caught it (it is
    killed then) or it ended first: the verdict does not depend on when the tool looks."""
    if has_child():
        sys.exit("tool.py: a test binary can only be run by a process that has no other child")
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    set_subreaper(True)
    fd = None
    try:
        started = time.monotonic()
        process = subprocess.Popen([binary, "--seed", "1", "--out", results], start_new_session=True,
                                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        rc, timed_out, used = None, False, 0.0
        fd = open_pidfd(process)
        while rc is None and not timed_out:
            step = started + limit.wall - time.monotonic()
            if limit.cpu != math.inf:
                step = min(step, max(limit.cpu - used, POLL_MIN_SECONDS), POLL_MAX_SECONDS)
            rc = wait_for(process, fd, max(step, 0))
            if rc is None:
                if limit.cpu != math.inf:
                    used = max(used, sum(tree_below(os.getpid()).values()))
                timed_out = used > limit.cpu or time.monotonic() - started >= limit.wall
        if rc is None:
            process.kill()
            rc = process.wait()
        wall = time.monotonic() - started
        if fd is not None:
            os.close(fd)
            fd = None
        kill_tree()
    finally:
        if fd is not None:
            os.close(fd)
        set_subreaper(False)
    after = resource.getrusage(resource.RUSAGE_CHILDREN)   # every process of the run is in it: all are reaped
    cpu = after.ru_utime + after.ru_stime - before.ru_utime - before.ru_stime
    return Run(rc, timed_out or cpu > limit.cpu, cpu, wall)


def link_and_run(command, out, limit=UNMEASURED):
    """Link COMMAND (`-o BIN` appended) in a fresh scratch directory, run it under LIMIT, write the record to OUT;
    returns the Run (its CPU and wall time are never stored: a record is a function of the verdict only, and a
    timeout is one record however far the run got)."""
    with tempfile.TemporaryDirectory(prefix="mutant-") as scratch:
        binary = os.path.join(scratch, "bin")
        done = subprocess.run(command + ["-o", binary], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if done.returncode != 0:
            sys.stderr.buffer.write(done.stderr)
            sys.exit("tool.py: linking failed with status %d" % done.returncode)
        results = os.path.join(scratch, "results.jsonl")
        run = run_binary(binary, results, limit)
        text = None
        if os.path.isfile(results) and not run.timed_out:
            with open(results, "rb") as handle:
                text = handle.read().decode("utf-8", "replace")
        write_json(out, {"rc": normalise_rc(run.rc, run.timed_out), "timed_out": run.timed_out,
                         "results": None if text is None else normalise_results(text)})
    return run


def cmd_linkrun(argv):
    argv, command = split_command(argv)
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    link_and_run(command, args.out)


def stop_kill(record):
    """Does this run record kill its mutant for good: the binary exited 1 and a result line is a failed check?
    (`rigor mutants` makes the same call from the stored text, and only a run it calls a failed check justifies a
    skipped one. A crash is not final: the verdict is killed-assert when any test fails a check, so a crash stays
    open to a later check failure.)"""
    if record["rc"] != 1 or record["timed_out"] or not record["results"]:
        return False
    for raw in record["results"].split("\n"):
        if not raw:
            continue
        try:
            obj = json.loads(raw)
        except ValueError:
            continue
        if isinstance(obj, dict) and obj.get("status") != "pass" and isinstance(obj.get("reason"), str) \
                and CHECK_FAILURE.match(obj["reason"]):
            return True
    return False


def prior_killer(path):
    """The test that killed the mutant in an earlier group's record file (`--prior`), or None."""
    runs = read_json(path)["runs"]
    for name, record in runs.items():
        if "killed_by" in record:
            return record["killed_by"]
        if stop_kill(record):
            return name
    return None


def parse_group_args(argv):
    """(stop-on, [(test, [objects])], [(objects, out, prior or None)], baseline objects or None) of the arguments
    before `--`."""
    stop, tests, items, index, baseline = "assert", [], [], 0, None
    while index < len(argv):
        flag = argv[index]
        try:
            if flag == "--stop-on":
                stop = argv[index + 1]
                index += 2
            elif flag == "--test":
                count = int(argv[index + 2])
                objects = argv[index + 3:index + 3 + count]
                if count < 0 or len(objects) != count:
                    raise ValueError
                tests.append((argv[index + 1], objects))
                index += 3 + count
            elif flag == "--item":
                count = int(argv[index + 1])
                item = argv[index + 2:index + 3 + count]
                if count < 1 or len(item) != count + 1:
                    raise ValueError
                items.append([item[1:], item[0], None])
                index += 3 + count
            elif flag == "--baseline" and baseline is None:
                count = int(argv[index + 1])
                baseline = argv[index + 2:index + 2 + count]
                if count < 1 or len(baseline) != count:
                    raise ValueError
                index += 2 + count
            elif flag == "--prior" and items and items[-1][2] is None:
                items[-1][2] = argv[index + 1]
                index += 2
            else:
                sys.exit("tool.py: unexpected argument %r" % flag)
        except (IndexError, ValueError):
            sys.exit("tool.py: bad %s arguments" % flag)
    if stop not in ("assert", "never") or not tests or len({name for name, _ in tests}) != len(tests):
        sys.exit("tool.py: --stop-on assert|never and distinct --test names are needed")
    return stop, tests, [tuple(item) for item in items], baseline


def link_and_record(command, limit=UNMEASURED):
    """(link_and_run's record for COMMAND as a dict (no file), the Run)."""
    with tempfile.TemporaryDirectory(prefix="mutant-") as scratch:
        out = os.path.join(scratch, "record.json")
        run = link_and_run(command, out, limit)
        return read_json(out), run


def fill_slots(command, test_objects, objects):
    line = []
    for word in command:
        line.extend(test_objects if word == TEST_SLOT else objects if word == OBJECT_SLOT else [word])
    return line


class Limits:
    """The Limit of each test binary: from its unmutated run (BASELINE objects), made the first time a mutant needs
    it, in this action, so that it is measured on the same machine at the same load (T122). Without baseline objects
    every limit is UNMEASURED."""

    def __init__(self, command, baseline):
        self.command, self.baseline, self.known = command, baseline, {}

    def of(self, name, test_objects):
        if self.baseline is None:
            return UNMEASURED
        if name not in self.known:
            run = link_and_record(fill_slots(self.command, test_objects, self.baseline), UNMEASURED)[1]
            self.known[name] = adaptive_limit(run.cpu, run.wall, run.timed_out)
        return self.known[name]


def cmd_linkrun_batch(argv):
    argv, command = split_command(argv)
    stop, tests, items, baseline = parse_group_args(argv)
    limits = Limits(command, baseline)
    for slot in (OBJECT_SLOT, TEST_SLOT):
        if command.count(slot) != 1:
            sys.exit("tool.py: the link command must contain %s exactly once" % slot)
    for objects, out, prior in items:
        killer = None if prior is None or stop == "never" else prior_killer(prior)
        runs = {}
        for name, test_objects in tests:
            if killer is not None:
                runs[name] = {"killed_by": killer}
                continue
            runs[name], _ = link_and_record(fill_slots(command, test_objects, objects), limits.of(name, test_objects))
            if stop == "assert" and stop_kill(runs[name]):
                killer = name
        write_json(out, {"runs": runs})


def cmd_collect(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--manifest", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    manifest = read_json(args.manifest)
    sources = []
    mutants = []
    for entry in manifest["sources"]:
        gen = read_json(entry["gen"])
        sources.append({"file": gen["file"], "sha256": gen["sha256"],
                        "definitions": gen["definitions"], "functions": gen["functions"],
                        "skipped": gen["skipped"], "hidden": gen["hidden"],
                        "baseline": read_json(entry["baseline"]),
                        "baseline_o0": read_json(entry["baseline_o0"]), "original": read_json(entry["original"])})
        extra = manifest["mutants"].get(entry["rel"], {})
        for mutant in gen["mutants"]:
            item = dict(mutant)
            item["compile"] = read_json(extra[mutant["id"]]["info"])
            if "o0" in extra[mutant["id"]]:  # only a candidate for equivalent / duplicate has one (B15)
                low = read_json(extra[mutant["id"]]["o0"])
                item["compile"]["o0"] = {"status": low["status"], "hash": low["hash"]}
            item["runs"] = {}
            for path in extra[mutant["id"]]["runs"]:   # one file per group of tests, in the order of the groups
                item["runs"].update(read_json(path)["runs"])
            mutants.append(item)
    baseline = {test: read_json(path) for test, path in manifest["baseline_runs"].items()}
    write_json(args.out, {"schema": 1, "label": manifest["label"], "tests": manifest["tests"],
                          "sources": sources, "baseline_runs": baseline, "mutants": mutants})


COMMANDS = {"compile": cmd_compile, "compile-batch": cmd_compile_batch, "hash": cmd_hash, "linkrun": cmd_linkrun,
            "linkrun-batch": cmd_linkrun_batch, "collect": cmd_collect}


if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in COMMANDS:
        sys.exit("usage: tool.py {%s} ..." % "|".join(COMMANDS))
    COMMANDS[sys.argv[1]](sys.argv[2:])
