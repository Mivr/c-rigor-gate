"""A run of a mutant's test binary (mutate/tool.py `run_binary`, T141) leaves no process behind, however it ends, and
its limit is on the CPU time of its process tree, with a wall-clock backstop for a run that blocks.

The fixture stands in for a ctest binary: `--seed 1 --out RESULTS` like one, and in the mode `leak` it does what ctest
does around a hanging test: it forks a child that puts itself in its own process group (`setpgid(0, 0)`) and spins
forever, and waits for it. It is built with the host C compiler where there is one; the same program in Python is
always tested as well, so the stand-in is known to behave the same. A fixture writes the pids it starts to
`RESULTS.pids`.
"""

import ctypes
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

from tests.run_parallel import effective_cpus
from tests.test_mutate_batch import quiet
from tests.test_mutate_tool import tool

PASS_LINE = '{"id":"t/a","status":"pass","asserts":2,"reason":""}'
FAIL_LINE = '{"id":"t/a","status":"fail","asserts":1,"reason":"1 of 2 checks failed; first: a.c:3"}'
MODES = ("leak", "escape", "sleep", "work", "workfail", "pass")
PR_GET_CHILD_SUBREAPER = 37   # <linux/prctl.h>
WORK_CPU_SECONDS = 0.3   # what `work` and `workfail` compute before they report: a fixed amount of CPU time

FIXTURE_C = r"""
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const char *g_out;

static void put(const char *suffix, const char *text)
{
    char path[4096];
    FILE *f;
    (void)snprintf(path, sizeof path, "%s%s", g_out, suffix);
    f = fopen(path, "a");
    if (f == NULL || fputs(text, f) < 0 || fclose(f) != 0) {
        _exit(3);
    }
}

static void pids(pid_t a, pid_t b)
{
    char line[64];
    (void)snprintf(line, sizeof line, "%ld %ld\n", (long)a, (long)b);
    put(".pids", line);
}

static void spin(void)
{
    volatile unsigned long n = 0;
    for (;;) {
        n = n + 1;
    }
}

static void burn(double seconds)
{
    struct timespec t;
    do {
        if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t) != 0) {
            _exit(3);
        }
    } while ((double)t.tv_sec + (double)t.tv_nsec / 1e9 < seconds);
}

int main(int argc, char **argv)
{
    int i;
    for (i = 1; i + 1 < argc; i++) {
        if (strcmp(argv[i], "--out") == 0) {
            g_out = argv[i + 1];
        }
    }
    if (g_out == NULL) {
        return 2;
    }
    if (strcmp(MODE, "leak") == 0) {          /* ctest around a hanging test, without ctest's own timeout */
        pid_t child = fork();
        if (child == 0) {
            if (setpgid(0, 0) != 0) {
                _exit(3);
            }
            spin();
        }
        pids(getpid(), child);
        (void)waitpid(child, NULL, 0);
        return 1;
    }
    if (strcmp(MODE, "escape") == 0) {        /* passes and leaves a spinning child in a session of its own */
        int ready[2];
        char byte;
        pid_t child;
        if (pipe(ready) != 0) {
            return 3;
        }
        child = fork();
        if (child == 0) {
            if (setsid() < 0 || write(ready[1], "x", 1) != 1) {
                _exit(3);
            }
            spin();
        }
        if (read(ready[0], &byte, 1) != 1) {
            return 3;
        }
        pids(getpid(), child);
        put("", PASS_LINE "\n");
        return 0;
    }
    if (strcmp(MODE, "sleep") == 0) {         /* blocks: no CPU time, no end */
        pids(getpid(), getpid());
        for (;;) {
            (void)pause();
        }
    }
    if (strcmp(MODE, "work") == 0 || strcmp(MODE, "workfail") == 0) {
        burn(WORK_CPU_SECONDS);
    }
    if (strcmp(MODE, "workfail") == 0) {
        put("", FAIL_LINE "\n");
        return 1;
    }
    put("", PASS_LINE "\n");
    return 0;
}
"""

FIXTURE_PY = r"""
import os, sys, time
MODE, PASS_LINE, FAIL_LINE, WORK_CPU_SECONDS = %(mode)r, %(pass_line)r, %(fail_line)r, %(work)r
out = sys.argv[sys.argv.index("--out") + 1]


def put(suffix, text):
    with open(out + suffix, "a") as handle:
        handle.write(text)


def spin():
    while True:
        pass


if MODE == "leak":
    child = os.fork()
    if child == 0:
        os.setpgid(0, 0)
        spin()
    put(".pids", "%%d %%d\n" %% (os.getpid(), child))
    os.waitpid(child, 0)
    sys.exit(1)
if MODE == "escape":
    ready = os.pipe()
    child = os.fork()
    if child == 0:
        os.setsid()
        os.write(ready[1], b"x")
        spin()
    os.read(ready[0], 1)
    put(".pids", "%%d %%d\n" %% (os.getpid(), child))
    put("", PASS_LINE + "\n")
    sys.exit(0)
if MODE == "sleep":
    put(".pids", "%%d %%d\n" %% (os.getpid(), os.getpid()))
    while True:
        time.sleep(3600)
if MODE in ("work", "workfail"):
    while time.process_time() < WORK_CPU_SECONDS:
        pass
if MODE == "workfail":
    put("", FAIL_LINE + "\n")
    sys.exit(1)
put("", PASS_LINE + "\n")
"""

LINKER = """#!/bin/sh
# fake linker: TEST_OBJECT MUTANT_OBJECT -o BIN; the binary is the mutant's object (a fixture program)
cp "$2" "$4"; chmod +x "$4"
"""


def build_fixtures(directory, kind):
    """{mode: path of the fixture program in that mode}, compiled C (`kind` "c") or Python scripts ("python")."""
    paths = {}
    for mode in MODES:
        path = os.path.join(directory, "%s_%s" % (kind, mode))
        if kind == "c":
            source = path + ".c"
            Path(source).write_text(FIXTURE_C)
            defines = ['-DMODE="%s"' % mode, "-DWORK_CPU_SECONDS=%r" % WORK_CPU_SECONDS,
                       "-DPASS_LINE=%s" % json.dumps(PASS_LINE), "-DFAIL_LINE=%s" % json.dumps(FAIL_LINE)]
            subprocess.run([shutil.which("cc"), "-O1", "-o", path, source] + defines, check=True)
        else:
            text = FIXTURE_PY % {"mode": mode, "pass_line": PASS_LINE, "fail_line": FAIL_LINE, "work": WORK_CPU_SECONDS}
            Path(path).write_text("#!%s -I\n%s" % (sys.executable, text))
            os.chmod(path, 0o755)
        paths[mode] = path
    return paths


def proc_stat(pid):
    """The fields of /proc/PID/stat after the name (state, ppid, pgrp, session, ...), or None when it is gone."""
    try:
        return Path("/proc/%s/stat" % pid).read_bytes().rsplit(b")", 1)[1].split()
    except (OSError, IndexError):
        return None


def all_pids():
    return [int(name) for name in os.listdir("/proc") if name.isdigit()]


def session_members(session):
    """The pids of every process (a zombie too) whose session is SESSION."""
    members = []
    for pid in all_pids():
        fields = proc_stat(pid)
        if fields is not None and int(fields[3]) == session:
            members.append(pid)
    return members


def started_from(directory):
    """The pids of every process whose command line names a path below DIRECTORY."""
    found = []
    for pid in all_pids():
        try:
            if directory.encode() in Path("/proc/%d/cmdline" % pid).read_bytes():
                found.append(pid)
        except OSError:
            pass
    return found


class FixtureCase(unittest.TestCase):
    KIND = "python"

    @classmethod
    def setUpClass(cls):
        cls.class_dir = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.class_dir.cleanup)
        cls.fixtures = build_fixtures(cls.class_dir.name, cls.KIND)

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.results = os.path.join(self.dir.name, "results.jsonl")
        self.addCleanup(self.kill_what_is_left)

    def kill_what_is_left(self):
        """A failing test must not leave its spinning fixture on the machine."""
        for pid in self.started():
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

    def started(self):
        """The pids the fixture said it started (itself first)."""
        try:
            return [int(word) for word in Path(self.results + ".pids").read_text().split()]
        except OSError:
            return []

    def assertNothingIsLeft(self):
        pids = self.started()
        self.assertEqual(len(pids), 2, "the fixture did not get as far as writing its pids")
        self.assertEqual([pid for pid in pids if proc_stat(pid) is not None], [], "a process of the run is still there")
        self.assertEqual(session_members(pids[0]), [], "the session of the run still has a process")
        self.assertEqual(started_from(self.class_dir.name), [], "a fixture process is still there")

    def batch(self, mutants, baseline="pass", own_process=False):
        """`linkrun-batch` of the fixtures MUTANTS as the mutants of one test, with BASELINE as the unmutated binary;
        {mutant: record}. The tool derives the limits itself. OWN_PROCESS: through the command line (a test with
        children of its own cannot run a binary in this process)."""
        linker = os.path.join(self.dir.name, "ld")
        Path(linker).write_text(LINKER)
        os.chmod(linker, 0o755)
        argv = ["--baseline", "1", self.fixtures[baseline], "--test", "t1", "1", os.devnull]
        for name in mutants:
            argv += ["--item", "1", os.path.join(self.dir.name, "m_%s.json" % name), self.fixtures[name]]
        argv += ["--", linker, tool.TEST_SLOT, tool.OBJECT_SLOT]
        if own_process:   # the scratch directories of the runs go below self.dir: `started_from` names them
            done = subprocess.run([sys.executable, "-I", "-B", tool.__file__, "linkrun-batch"] + argv,
                                  env=dict(os.environ, TMPDIR=self.dir.name), capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr)
        else:
            self.addCleanup(setattr, tempfile, "tempdir", tempfile.tempdir)
            tempfile.tempdir = self.dir.name
            code, err = quiet(tool.cmd_linkrun_batch, argv)
            self.assertIsNone(code, err)
        self.assertEqual(started_from(self.dir.name), [], "a process of a run is still there")
        return {name: json.loads(Path(self.dir.name, "m_%s.json" % name).read_text())["runs"]["t1"] for name in mutants}


class NoProcessIsLeftTest(FixtureCase):
    """Whatever the binary started is gone when `run_binary` returns: killed, and reaped (no zombie either)."""

    def test_a_run_over_its_cpu_limit_is_killed_with_the_child_that_left_the_process_group(self):
        limit = tool.Limit(0.5, 20)
        run = tool.run_binary(self.fixtures["leak"], self.results, limit)
        self.assertEqual((run.rc, run.timed_out), (-signal.SIGKILL, True))
        self.assertNothingIsLeft()
        self.assertGreater(run.cpu, limit.cpu - 0.02)   # it was the CPU limit that ended it ...
        self.assertLess(run.cpu, limit.cpu + 0.3)       # ... and close to it: the child did not spin on
        self.assertLess(run.wall, 6)                    # far from the 20 s backstop

    def test_a_run_that_ends_by_itself_leaves_nothing_either_even_in_another_session(self):
        run = tool.run_binary(self.fixtures["escape"], self.results, tool.Limit(0.5, 20))
        self.assertEqual((run.rc, run.timed_out), (0, False))
        self.assertEqual(Path(self.results).read_text(), PASS_LINE + "\n")
        self.assertNothingIsLeft()

    def test_the_same_without_a_cpu_limit(self):
        """`linkrun`, a batch without `--baseline` and the unmutated run have only the wall limit."""
        run = tool.run_binary(self.fixtures["escape"], self.results)
        self.assertEqual((run.rc, run.timed_out), (0, False))
        self.assertNothingIsLeft()

    def test_a_run_that_blocks_meets_the_wall_backstop(self):
        started = time.monotonic()
        run = tool.run_binary(self.fixtures["sleep"], self.results, tool.Limit(0.5, 1.0))
        self.assertEqual((run.rc, run.timed_out), (-signal.SIGKILL, True))
        self.assertGreaterEqual(run.wall, 1.0)
        self.assertLess(time.monotonic() - started, 6)
        self.assertLess(run.cpu, 0.3)
        self.assertNothingIsLeft()

    def assertNoSubreaper(self):
        flag = ctypes.c_int(-1)
        self.assertEqual(ctypes.CDLL(None).prctl(PR_GET_CHILD_SUBREAPER, ctypes.byref(flag), 0, 0, 0), 0)
        self.assertEqual(flag.value, 0)

    def test_the_process_is_a_subreaper_for_the_time_of_a_run_only(self):
        self.assertNoSubreaper()
        self.assertTrue(tool.run_binary(self.fixtures["leak"], self.results, tool.Limit(0.2, 20)).timed_out)
        self.assertNoSubreaper()

    def test_a_process_with_another_child_may_not_run_a_binary_and_the_child_is_not_touched(self):
        """Everything below the tool is killed after a run, so nothing of anybody else may be below it."""
        for ended in (False, True):   # a child that runs, and one that has ended and is not reaped yet
            with self.subTest(ended=ended):
                bystander = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(%d)" % (0 if ended else 600)])
                self.addCleanup(bystander.wait)
                self.addCleanup(bystander.kill)
                if ended:
                    os.waitid(os.P_PID, bystander.pid, os.WEXITED | os.WNOWAIT)   # it has ended; it stays to be reaped
                code, _ = quiet(lambda path: tool.run_binary(path, self.results), self.fixtures["pass"])
                self.assertIsNotNone(code)
                self.assertFalse(os.path.exists(self.results), "the binary was run")
                self.assertEqual(bystander.poll(), 0 if ended else None)   # its status is still its parent's to read
                self.assertNoSubreaper()
                bystander.kill()
                bystander.wait()

    def test_a_binary_that_cannot_be_run_is_an_error_not_a_verdict(self):
        with self.assertRaises(OSError):
            tool.run_binary(os.path.join(self.dir.name, "missing"), self.results)
        self.assertNoSubreaper()


class CpuLimitTest(FixtureCase):
    def test_a_run_inside_its_cpu_limit_is_not_a_timeout(self):
        run = tool.run_binary(self.fixtures["work"], self.results, tool.Limit(0.5, 20))
        self.assertEqual((run.rc, run.timed_out), (0, False))
        self.assertGreaterEqual(run.cpu, WORK_CPU_SECONDS)   # the whole tree is counted ...
        self.assertLess(run.cpu, 0.5)                        # ... and only it

    def test_a_run_over_its_cpu_limit_is_a_timeout_even_when_no_poll_saw_it(self):
        """The verdict is a function of the CPU time used, not of when the tool happened to look."""
        for name in ("POLL_MIN_SECONDS", "POLL_MAX_SECONDS"):
            self.addCleanup(setattr, tool, name, getattr(tool, name))
            setattr(tool, name, 30)
        run = tool.run_binary(self.fixtures["work"], self.results, tool.Limit(0.1, 20))
        self.assertEqual((run.rc, run.timed_out), (0, True))   # it ended by itself, over the limit

    def test_the_cpu_time_of_a_child_counts_while_it_runs(self):
        run = tool.run_binary(self.fixtures["leak"], self.results, tool.Limit(0.2, 20))
        self.assertTrue(run.timed_out)
        self.assertLess(run.cpu, 0.5)
        self.assertLess(run.wall, 6)


class WaitTest(FixtureCase):
    """How `run_binary` waits for the binary: on a pidfd where there is one, polling otherwise; the same verdicts."""

    def forced(self, how):
        """Run with the pidfd path made unavailable: HOW is "missing" (no os.pidfd_open) or "fails" (it raises)."""
        if how == "missing":
            if hasattr(os, "pidfd_open"):
                self.addCleanup(setattr, os, "pidfd_open", os.pidfd_open)
                delattr(os, "pidfd_open")
        else:
            self.addCleanup(setattr, os, "pidfd_open", getattr(os, "pidfd_open", None))
            os.pidfd_open = self.refuse

    @staticmethod
    def refuse(pid):
        raise OSError(38, "pidfd_open")

    def spy_poll(self):
        """Make `Popen.wait(timeout)` fail the test: the pidfd path must not poll."""
        def poll(*args, **kwargs):
            raise AssertionError("polled with Popen.wait(timeout)")
        original = subprocess.Popen.wait
        def wait(process, timeout=None):
            return poll() if timeout is not None else original(process)
        self.addCleanup(setattr, subprocess.Popen, "wait", original)
        subprocess.Popen.wait = wait

    def test_the_pidfd_path_waits_without_polling_and_closes_its_descriptor(self):
        if not hasattr(os, "pidfd_open"):
            self.skipTest("no os.pidfd_open on this machine; the fallback is tested instead")
        self.spy_poll()
        before = len(os.listdir("/proc/self/fd"))
        run = tool.run_binary(self.fixtures["pass"], self.results, tool.Limit(5, 20))
        self.assertEqual((run.rc, run.timed_out), (0, False))
        self.assertEqual(len(os.listdir("/proc/self/fd")), before)

    def test_the_pidfd_wait_returns_when_the_binary_ends_not_at_a_poll(self):
        if not hasattr(os, "pidfd_open"):
            self.skipTest("no os.pidfd_open on this machine; the fallback is tested instead")
        process = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(0.1)"])
        self.addCleanup(process.wait)
        fd = tool.open_pidfd(process)
        self.assertIsNotNone(fd)
        self.addCleanup(os.close, fd)
        self.assertIsNone(tool.wait_for(process, fd, 0))          # still running: a zero wait is a look
        started = time.monotonic()
        self.assertEqual(tool.wait_for(process, fd, 30), 0)       # woken by the exit, long before 30 s
        self.assertLess(time.monotonic() - started, 5)

    def test_the_fallback_gives_the_same_verdicts(self):
        for how in ("missing", "fails"):
            with self.subTest(how=how):
                self.forced(how)
                probe = subprocess.Popen([sys.executable, "-I", "-c", "pass"])
                self.assertIsNone(tool.open_pidfd(probe))
                probe.wait()   # the tool wants no child of this process when it runs a binary
                self.assertEqual(tool.run_binary(self.fixtures["pass"], self.results, tool.Limit(5, 20)).rc, 0)
                run = tool.run_binary(self.fixtures["leak"], self.results, tool.Limit(0.2, 20))
                self.assertTrue(run.timed_out)
                self.assertEqual(run.rc, -signal.SIGKILL)
                run = tool.run_binary(self.fixtures["sleep"], self.results, tool.Limit(0.5, 1.0))
                self.assertTrue(run.timed_out)

    def test_the_pidfd_path_gives_the_same_verdicts(self):
        if not hasattr(os, "pidfd_open"):
            self.skipTest("no os.pidfd_open on this machine; the fallback is tested instead")
        self.assertEqual(tool.run_binary(self.fixtures["pass"], self.results, tool.Limit(5, 20)).rc, 0)
        run = tool.run_binary(self.fixtures["leak"], self.results, tool.Limit(0.2, 20))
        self.assertEqual((run.timed_out, run.rc), (True, -signal.SIGKILL))
        run = tool.run_binary(self.fixtures["sleep"], self.results, tool.Limit(0.5, 1.0))
        self.assertTrue(run.timed_out)
        self.assertTrue(tool.run_binary(self.fixtures["work"], self.results, tool.Limit(0.1, 20)).timed_out)


class RecordTest(FixtureCase):
    """Through `linkrun-batch`, with the limits the tool derives itself from the unmutated run (`pass`: a few ms)."""

    def test_a_timeout_is_one_record_and_the_other_records_are_what_they_were(self):
        runs = self.batch(["leak", "workfail", "work", "escape"])
        self.assertEqual(runs["leak"], {"rc": -9, "timed_out": True, "results": None})
        self.assertEqual(runs["workfail"], {"rc": 1, "timed_out": False, "results": tool.normalise_results(FAIL_LINE + "\n")})
        self.assertTrue(tool.stop_kill(runs["workfail"]))
        self.assertEqual(runs["work"], {"rc": 0, "timed_out": False, "results": tool.normalise_results(PASS_LINE + "\n")})
        self.assertEqual(runs["escape"], runs["work"])

    def test_a_run_that_ended_over_its_cpu_limit_stores_the_same_record_as_one_that_was_killed(self):
        for name in ("POLL_MIN_SECONDS", "POLL_MAX_SECONDS"):
            self.addCleanup(setattr, tool, name, getattr(tool, name))
            setattr(tool, name, 30)
        for name, value in (("CPU_MIN_SECONDS", 0.1), ("TIMEOUT_FACTOR", 1)):   # the limit: 0.1 s of CPU
            self.addCleanup(setattr, tool, name, getattr(tool, name))
            setattr(tool, name, value)
        self.assertEqual(self.batch(["work"])["work"], {"rc": -9, "timed_out": True, "results": None})


class BusyMachineTest(FixtureCase):
    """Load stretches the wall time of a healthy run, not its CPU time: with three spinning processes per CPU a run
    that computes for 0.3 s lasts longer than 0.5 s (a wall limit of that size would call it a timeout), and it still
    is what it is under the CPU limit of 0.5 s: a pass stays a pass and a failed check stays a failed check."""

    def setUp(self):
        super().setUp()
        # each in a session of its own, as every run is: where the kernel schedules by session (sched_autogroup), the
        # spinners of one session would together count as one competitor and not slow the run down
        self.spinners = [subprocess.Popen([sys.executable, "-I", "-c", "while True: pass"], start_new_session=True)
                         for _ in range(3 * effective_cpus())]
        self.addCleanup(self.stop_spinners)

    def stop_spinners(self):
        for process in self.spinners:
            process.kill()
        for process in self.spinners:
            process.wait()

    def test_load_does_not_turn_a_pass_or_a_failed_check_into_a_timeout(self):
        self.assertEqual(tool.CPU_MIN_SECONDS, 0.5)
        started = time.monotonic()
        subprocess.run([self.fixtures["work"], "--seed", "1", "--out", self.results], start_new_session=True, check=True)
        self.assertGreater(time.monotonic() - started, tool.CPU_MIN_SECONDS,
                           "the machine is not busy enough for this test to show anything")
        runs = self.batch(["work", "workfail", "leak"], own_process=True)
        self.assertEqual((runs["work"]["rc"], runs["work"]["timed_out"]), (0, False))
        self.assertEqual((runs["workfail"]["rc"], runs["workfail"]["timed_out"]), (1, False))
        self.assertTrue(tool.stop_kill(runs["workfail"]))
        self.assertEqual(runs["leak"], {"rc": -9, "timed_out": True, "results": None})   # and a hang is still a hang


class TreeTest(unittest.TestCase):
    def test_the_tree_below_a_process_is_its_descendants_only(self):
        shells = [subprocess.Popen(["/bin/sh", "-c", "sleep 600 & wait"], start_new_session=True) for _ in range(2)]
        for shell in shells:
            self.addCleanup(shell.wait)
            self.addCleanup(os.killpg, shell.pid, signal.SIGKILL)   # the shell and its sleep
        deadline = time.monotonic() + 10
        while not all(tool.tree_below(shell.pid) for shell in shells) and time.monotonic() < deadline:
            pass   # until each shell has forked its sleep
        below = [tool.tree_below(shell.pid) for shell in shells]
        ours = tool.tree_below(os.getpid())
        self.assertEqual([len(tree) for tree in below], [1, 1])
        self.assertFalse(set(below[0]) & set(below[1]))
        self.assertEqual({shells[0].pid, shells[1].pid} | set(below[0]) | set(below[1]), set(ours))
        self.assertTrue(all(isinstance(seconds, float) and seconds >= 0 for seconds in ours.values()))


if shutil.which("cc") is not None:
    class NoProcessIsLeftCTest(NoProcessIsLeftTest):
        KIND = "c"

    class CpuLimitCTest(CpuLimitTest):
        KIND = "c"

    class RecordCTest(RecordTest):
        KIND = "c"

    class BusyMachineCTest(BusyMachineTest):
        KIND = "c"


if __name__ == "__main__":
    unittest.main()
