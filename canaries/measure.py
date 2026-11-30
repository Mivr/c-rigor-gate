"""Resource meter for a whole canary-pack run (T025). Python 3 standard library only.

    python3 -I -B canaries/measure.py [--sample S] [--breakdown] -- selftest/canaries.sh [runner args]

Runs the command with TMPDIR pointing at a fresh private directory and samples /proc while it runs.
A process counts if it descends from the command or has its working directory inside that directory
(Buck2 daemons detach, so their cwd is the way to find them). Reports, as one line:
wall seconds, local CPU seconds (user+system of every counted process, daemons included), peak
total RSS (MiB) and peak scratch disk (MiB, apparent size of regular files). Worker time is not here:
it comes from tools/lanes/buck2_stats.py over the kept trees.

--breakdown (#356) also prints, per grade of each canary (`<id>/grade`, `<id>/control`): its wall, `prepare` (from
the start of `rigor grade` to its first `buck2` command), every `buck2` command that `rigor grade` started, with its
wall, `judges` (the rest of the wall, outside any `buck2` command) and the number of Buck2 daemons (distinct
`--daemon-id`) in its trees. Buck2's own helpers (`debug persist-event-logs`, forkservers) are not commands. It
samples every 0.05 s unless --sample says otherwise; a command shorter than the period can be missed, and every end
is known to one period.
"""

import argparse
import collections
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

TICK = os.sysconf("SC_CLK_TCK")
PAGE = os.sysconf("SC_PAGE_SIZE")
WORK_NAMES = ("grade", "control")
NAMED_SUBCOMMANDS = ("log", "debug", "audit")


def read_stat(pid):
    try:
        with open("/proc/%d/stat" % pid, "rb") as handle:
            raw = handle.read()
    except OSError:
        return None
    rest = raw[raw.rindex(b")") + 2:].split()
    return int(rest[1]), (int(rest[11]) + int(rest[12])) / TICK, int(rest[21]) * PAGE, int(rest[19])


def counted(pid, ppid, roots, scratch):
    if ppid in roots:
        return True
    try:
        return os.readlink("/proc/%d/cwd" % pid).startswith(scratch)
    except OSError:
        return False


def disk_bytes(path):
    total = 0
    for base, _dirs, files in os.walk(path):
        for name in files:
            try:
                st = os.lstat(os.path.join(base, name))
            except OSError:
                continue
            total += st.st_blocks * 512
    return total


def read_argv(pid):
    try:
        with open("/proc/%d/cmdline" % pid, "rb") as handle:
            raw = handle.read()
        cwd = os.readlink("/proc/%d/cwd" % pid)
    except OSError:
        return None
    return [os.fsdecode(part) for part in raw.split(b"\0") if part], cwd


def boot_time():
    with open("/proc/uptime", encoding="ascii") as handle:
        return time.time() - float(handle.read().split()[0])


Seen = collections.namedtuple("Seen", "pid ppid argv cwd start")
Span = collections.namedtuple("Span", "seen label start end")


class Trace:
    def __init__(self, scratch):
        self.scratch, self.boot = scratch, boot_time()
        self.seen, self.last = {}, {}

    def see(self, pid, ppid, start, now):
        key = (pid, start)
        if key not in self.seen:
            found = read_argv(pid)
            if found is None:
                return
            self.seen[key] = Seen(pid, ppid, found[0], found[1], self.boot + start / TICK)
        self.last[key] = now

    def spans(self):
        return [Span(seen, None, seen.start, self.last[key]) for key, seen in self.seen.items()]


class Meter(threading.Thread):
    def __init__(self, root_pid, scratch, period, trace=None):
        super().__init__(daemon=True)
        self.roots, self.scratch, self.period = {root_pid}, scratch, period
        self.cpu, self.peak_rss, self.peak_disk = {}, 0, 0
        self.trace = trace
        self.stop = threading.Event()

    def sample(self):
        rss_now = 0
        now = time.time()
        for name in os.listdir("/proc"):
            if not name.isdigit():
                continue
            pid = int(name)
            stat = read_stat(pid)
            if stat is None:
                continue
            ppid, cpu, rss, start = stat
            if pid in self.roots or counted(pid, ppid, self.roots, self.scratch):
                self.roots.add(pid)
                self.cpu[pid] = max(self.cpu.get(pid, 0.0), cpu)
                rss_now += rss
                if self.trace is not None:
                    self.trace.see(pid, ppid, start, now)
        self.peak_rss = max(self.peak_rss, rss_now)

    def run(self):
        last_disk = 0.0
        while not self.stop.is_set():
            self.sample()
            if time.time() - last_disk > 10:
                self.peak_disk = max(self.peak_disk, disk_bytes(self.scratch))
                last_disk = time.time()
            self.stop.wait(self.period)


def role(argv):
    name = os.path.basename(argv[0]) if argv else ""
    if name == "bash" and len(argv) > 1 and argv[1].endswith("/tools/buck2"):
        return "client", argv[2:]
    if name.startswith("buck2") and "daemon" in argv[1:]:
        return "daemon", []
    if name.startswith("buck2") and "forkserver" not in argv[1:]:
        return "client", argv[1:]
    if "grade" in argv and any(part.endswith("/rigor") for part in argv):
        return "rigor", []
    return None, []


def label(args):
    words = [word for word in args if not word.startswith("-")]
    if words[:1] and words[0] in NAMED_SUBCOMMANDS:
        return " ".join(words[:2])
    return words[0] if words else "?"


def grade_of(seen, roots):
    for path in [seen.cwd] + seen.argv:
        for root in roots:
            if not path.startswith(root + os.sep):
                continue
            parts = path[len(root) + 1:].split(os.sep)
            if len(parts) >= 3 and parts[2] in WORK_NAMES:
                return parts[1] + "/" + parts[2]
    return None


def daemon_id(argv):
    flag = "--daemon-id"
    return argv[argv.index(flag) + 1] if flag in argv[:-1] else " ".join(argv)


class Grade:
    def __init__(self):
        self.rigor, self.clients, self.daemons = None, [], set()

    def add(self, kind, span):
        if kind == "rigor":
            self.rigor = span if self.rigor is None or span.start < self.rigor.start else self.rigor
        elif kind == "daemon":
            self.daemons.add(daemon_id(span.seen.argv))
        else:
            self.clients.append(span)

    def commands(self):
        if self.rigor is not None:
            ran = [span for span in self.clients if span.seen.ppid == self.rigor.seen.pid]
        else:
            parents = {span.seen.pid for span in self.clients}
            ran = [span for span in self.clients if span.seen.ppid not in parents]
        return sorted(ran, key=lambda span: span.start)


def group(spans, roots):
    grades = collections.defaultdict(Grade)
    for span in spans:
        kind, args = role(span.seen.argv)
        name = grade_of(span.seen, roots) if kind else None
        if name is not None:
            grades[name].add(kind, span._replace(label=label(args)))
    return grades


def busy(commands, start, end):
    total, reach = 0.0, start
    for span in commands:
        low, high = max(span.start, reach), min(span.end, end)
        total += max(0.0, high - low)
        reach = max(reach, high)
    return total


def times(grade):
    commands = grade.commands()
    start = grade.rigor.start if grade.rigor else min(span.start for span in commands)
    end = grade.rigor.end if grade.rigor else max(span.end for span in commands)
    prepare = (commands[0].start if commands else end) - start
    in_buck2 = busy(commands, start, end)
    return {"wall": end - start, "prepare": prepare, "buck2": in_buck2, "judges": end - start - prepare - in_buck2,
            "commands": commands, "daemons": len(grade.daemons)}


def print_breakdown(trace):
    roots = sorted({trace.scratch, os.path.realpath(trace.scratch)})
    totals = collections.Counter()
    for name, grade in sorted(group(trace.spans(), roots).items()):
        if grade.rigor is None and not grade.commands():
            continue
        row = times(grade)
        print("BREAKDOWN %s: wall %.1fs, prepare %.1fs, buck2 %d commands %.1fs, judges %.1fs, daemons %d" % (
            name, row["wall"], row["prepare"], len(row["commands"]), row["buck2"], row["judges"], row["daemons"]))
        print("  " + " | ".join("%s %.2fs" % (span.label, span.end - span.start) for span in row["commands"]))
        totals.update(grades=1, commands=len(row["commands"]), daemons=row["daemons"], prepare=row["prepare"],
                      buck2=row["buck2"], judges=row["judges"])
    print("BREAKDOWN total: %d grades, %d buck2 commands, %d daemons, prepare %.0fs, buck2 %.0fs, judges %.0fs" % (
        totals["grades"], totals["commands"], totals["daemons"], totals["prepare"], totals["buck2"], totals["judges"]))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sample", type=float, default=None,
                        help="seconds between samples (0.5; 0.05 with --breakdown)")
    parser.add_argument("--breakdown", action="store_true",
                        help="per grade: prepare, each buck2 command, judges, daemons")
    parser.add_argument("--keep", action="store_true", help="leave the scratch directory (for buck2_stats)")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command:
        parser.error("no command")
    scratch = tempfile.mkdtemp(prefix="rigor-measure.", dir=os.environ.get("TMPDIR", "/var/tmp"))
    env = dict(os.environ, TMPDIR=scratch)
    started = time.time()
    child = subprocess.Popen(command, env=env)
    period = args.sample if args.sample is not None else (0.05 if args.breakdown else 0.5)
    trace = Trace(scratch) if args.breakdown else None
    meter = Meter(child.pid, scratch, period, trace)
    meter.start()
    code = child.wait()
    wall = time.time() - started
    meter.stop.set()
    meter.join()
    print("RESOURCES: wall %.0fs, local cpu %.0fs, peak rss %.0f MiB, peak scratch %.0f MiB, exit %d" % (
        wall, sum(meter.cpu.values()), meter.peak_rss / 2**20, meter.peak_disk / 2**20, code))
    if trace is not None:
        print_breakdown(trace)
    if args.keep:
        print("scratch kept: %s" % scratch)
    else:
        shutil.rmtree(scratch, ignore_errors=True)
    return code


if __name__ == "__main__":
    sys.exit(main())
