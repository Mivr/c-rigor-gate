"""#357: a grading tree keeps one Buck2 daemon from its first command to the end of the grade.

No gate stops the daemon of a tree another gate still builds in: the head tree's daemon is stopped once, when the
grade hands over to the witness tree (`grade_witness._head_layout`, its last command; `graph_later.Later._start_witness`
under `--engine graph`), and `grade.run` stops both at
the end. Each stop costs the next command a fresh daemon (about 0.5 s and the prelude analysis again) and, in an
uncached grade, a second toolchain verification. The measured counts are in docs/grade.md, "Daemons"."""

import ast
import json
import os
import pathlib
import resource
import subprocess
import sys
import time
import unittest
from types import SimpleNamespace
from unittest import mock

from rigor_lib import grade_context, grade_witness
from rigor_lib.errors import InternalError
from tests.helpers import GATE_DIR, TempDirTestCase

LIBRARY = GATE_DIR / "rigor_lib"
# module -> the functions that may stop a daemon
ALLOWED = {
    "grade.py": {"run"},                      # the end of the grade: both trees
    "grade_context.py": {"prepare_work"},     # a work directory left by an earlier run
    "grade_witness.py": {"_head_layout"},     # the head tree's last command, before the witness tree starts
    "graph_later.py": {"_start_witness"},     # the same moment under `--engine graph`, where _head_layout stops none
    "lane_mutants.py": {"run"},               # `rigor lane-mutants`: the end of its one run
}


def callers_of_kill(path):
    """The names of the functions in `path` that call `kill_daemon` (any spelling: `x.kill_daemon(...)` too)."""
    tree = ast.parse(path.read_text(encoding="utf-8"))
    found = set()
    for function in ast.walk(tree):
        if not isinstance(function, (ast.FunctionDef, ast.AsyncFunctionDef)):
            continue
        for node in ast.walk(function):
            if isinstance(node, ast.Call):
                name = node.func.attr if isinstance(node.func, ast.Attribute) else getattr(node.func, "id", None)
                if name == "kill_daemon":
                    found.add(function.name)
    return found


class OneDaemonPerTree(unittest.TestCase):
    def test_only_the_end_of_a_tree_stops_its_daemon(self):
        seen = {}
        for path in sorted(LIBRARY.glob("*.py")):
            callers = callers_of_kill(path)
            if callers:
                seen[path.name] = callers
        self.assertEqual(seen, ALLOWED)

    def test_the_scan_sees_a_stop_inside_a_finally(self):
        source = ("def gate(g):\n    try:\n        return 1\n    finally:\n"
                  "        grade_context.kill_daemon(g.tree)\n")
        path = mock.Mock()
        path.read_text.return_value = source
        self.assertEqual(callers_of_kill(path), {"gate"})

    def test_the_head_layout_stops_the_head_daemon_on_every_path(self):
        g = SimpleNamespace(tree="/w/tree", work="/w")
        for outcome in ("layout", RuntimeError("query failed")):
            with mock.patch.object(grade_witness.grade_mutants, "read_graded_layout",
                                   side_effect=[outcome]) as read, \
                    mock.patch("rigor_lib.grade_context.kill_daemon", return_value=0) as kill:
                if isinstance(outcome, Exception):
                    with self.assertRaises(RuntimeError):
                        grade_witness._head_layout(g)
                else:
                    self.assertEqual(grade_witness._head_layout(g), "layout")
            self.assertEqual(read.call_args.args[1].tree, "/w/tree")
            kill.assert_called_once_with("/w/tree")

    def test_a_head_daemon_that_outlives_its_stop_is_an_internal_error(self):
        # #357 review: never a head daemon beside the witness tree's.
        g = SimpleNamespace(tree="/w/tree", work="/w")
        with mock.patch.object(grade_witness.grade_mutants, "read_graded_layout", return_value="layout"), \
                mock.patch("rigor_lib.grade_context.kill_daemon", return_value=1):
            with self.assertRaisesRegex(InternalError, "1 process"):
                grade_witness._head_layout(g)


# A stand-in daemon: its working directory is inside the tree (as Buck2's is, `buck-out/v2`), and it takes a
# while to exit after SIGTERM, as a daemon that `buck2 kill` has told to stop may.
SLOW_DAEMON = """
import signal, sys, time
def stop(*_):
    time.sleep(1.0)
    sys.exit(0)
signal.signal(signal.SIGTERM, stop)
print("ready", flush=True)
while True:
    time.sleep(60)
"""
# A stand-in daemon that ignores SIGTERM: `buck2 kill` never gets rid of it.
STUBBORN_DAEMON = """
import signal, time
signal.signal(signal.SIGTERM, signal.SIG_IGN)
print("ready", flush=True)
while True:
    time.sleep(60)
"""
# `select.select` refuses a descriptor at or above FD_SETSIZE (1024); the wait is tested with one above it.
SELECT_BOUND = 1024
HIGH_DESCRIPTOR = 1500
HIGH_LIMIT = 4096
# `tools/buck2 kill` that asks the daemon to stop and returns at once, before it exited.
FAKE_BUCK2 = '#!/bin/bash\n[ "$1" = kill ] && kill -TERM "$(cat daemon.pid)"\nexit 0\n'


class StopWaits(TempDirTestCase):
    def daemon(self, tree, code=SLOW_DAEMON):
        cwd = tree / "buck-out" / "v2"
        cwd.mkdir(parents=True)
        child = subprocess.Popen([sys.executable, "-I", "-c", code], cwd=cwd, stdout=subprocess.PIPE)
        self.addCleanup(child.wait)
        self.addCleanup(lambda: child.poll() is None and child.kill())
        self.assertEqual(child.stdout.readline(), b"ready\n")
        child.stdout.close()
        (tree / "daemon.pid").write_text(str(child.pid))
        return child

    def test_a_stopped_tree_has_no_process_left(self):
        tree = self.sub("work") / "tree"
        (tree / "gate" / "tools").mkdir(parents=True)
        (tree / "gate" / "tools" / "buck2").write_text(FAKE_BUCK2)
        child = self.daemon(tree)
        started = time.monotonic()
        grade_context.kill_daemon(str(tree))
        self.assertIsNotNone(child.poll(), "kill_daemon returned while the daemon was still running")
        self.assertLess(time.monotonic() - started, grade_context.STOP_SECONDS)

    def test_a_stop_returns_what_it_could_not_stop(self):
        tree = self.sub("work") / "tree"
        (tree / "gate" / "tools").mkdir(parents=True)
        (tree / "gate" / "tools" / "buck2").write_text(FAKE_BUCK2)
        child = self.daemon(tree, STUBBORN_DAEMON)
        with mock.patch.object(grade_context, "STOP_SECONDS", 0.3):
            self.assertEqual(grade_context.kill_daemon(str(tree)), 1)
        self.assertIsNone(child.poll())
        with self.assertRaisesRegex(InternalError, "1 process"):
            grade_context.require_stopped(str(tree), 1)
        grade_context.require_stopped(str(tree), 0)

    def high_descriptor(self):
        """A descriptor number at or above `select.select`'s bound of 1024 that `dup2` accepts: the soft descriptor
        limit is raised (within the hard one) for this test and restored after it (#391)."""
        soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
        wanted = HIGH_LIMIT if hard == resource.RLIM_INFINITY else min(hard, HIGH_LIMIT)
        if wanted <= SELECT_BOUND:
            self.fail("the hard descriptor limit is %d: no descriptor at or above %d can be opened"
                      % (hard, SELECT_BOUND))
        if soft != resource.RLIM_INFINITY and soft < wanted:
            resource.setrlimit(resource.RLIMIT_NOFILE, (wanted, hard))
            self.addCleanup(resource.setrlimit, resource.RLIMIT_NOFILE, (soft, hard))
        return min(HIGH_DESCRIPTOR, wanted - 1)

    def test_the_wait_has_no_descriptor_limit(self):
        # `select.select` refuses a descriptor of 1024 or more; a stop must never raise.
        number = self.high_descriptor()
        self.assertGreaterEqual(number, SELECT_BOUND)
        tree = self.sub("tree")
        child = self.daemon(tree)
        [handle] = grade_context.tree_processes(str(tree))
        high = os.dup2(handle, number)
        os.close(handle)
        child.terminate()
        self.assertEqual(grade_context.wait_for_exit([high], 10), 0)

    def test_the_wait_has_a_bound_and_says_what_is_left(self):
        tree = self.sub("tree")
        child = self.daemon(tree)
        handles = grade_context.tree_processes(str(tree))
        self.assertEqual(len(handles), 1)
        self.assertEqual(grade_context.wait_for_exit(handles, 0.2), 1)
        child.terminate()
        self.assertEqual(grade_context.wait_for_exit(grade_context.tree_processes(str(tree)), 10), 0)

    def test_a_process_outside_the_tree_is_not_waited_for(self):
        tree, other = self.sub("tree"), self.sub("other")
        self.daemon(other)
        self.assertEqual(grade_context.tree_processes(str(tree)), [])


# A stand-in daemon process: what matters is its command line (`--daemon-id`), as Buck2's daemon has it.
IDLE = "import time\nprint('ready', flush=True)\ntime.sleep(60)\n"


class DaemonIdentity(TempDirTestCase):
    """The identity a verified mark is keyed on: the pid `buckd.info` records and that process's `--daemon-id`."""

    def setUp(self):
        super().setUp()
        self.tree = self.sub("work") / "tree"
        self.info = pathlib.Path(grade_context.daemon_info_path(str(self.tree)))

    def start(self, *argv):
        child = subprocess.Popen([sys.executable, "-I", "-c", IDLE] + list(argv), stdout=subprocess.PIPE)
        self.addCleanup(child.wait)
        self.addCleanup(lambda: child.poll() is None and child.kill())
        self.assertEqual(child.stdout.readline(), b"ready\n")
        child.stdout.close()
        return child

    def record(self, pid):
        self.info.parent.mkdir(parents=True, exist_ok=True)
        self.info.write_text(json.dumps({"pid": pid, "endpoint": "tcp:1", "version": "v", "auth_token": "x"}))

    def test_the_info_file_is_where_the_pinned_buck2_writes_it(self):
        # Seen in the farm image: $HOME/.buck/buckd/<project root without the leading slash>/v2/buckd.info
        want = self.tmp / "work" / "home" / ".buck" / "buckd" / str(self.tree.resolve()).lstrip("/") / "v2" / "buckd.info"
        self.assertEqual(self.info, want)

    def test_a_restarted_daemon_has_another_identity(self):
        first = self.start("daemon", "--daemon-id", "aaaa")
        self.record(first.pid)
        self.assertEqual(grade_context.daemon_identity(str(self.tree)), (first.pid, "aaaa"))
        first.kill()
        first.wait()
        self.assertIsNone(grade_context.daemon_identity(str(self.tree)))   # buckd.info names a dead pid
        second = self.start("daemon", "--daemon-id", "bbbb")
        self.record(second.pid)
        self.assertEqual(grade_context.daemon_identity(str(self.tree)), (second.pid, "bbbb"))

    def test_a_restart_behind_the_gate_makes_the_mark_stale(self):
        first = self.start("daemon", "--daemon-id", "aaaa")
        self.record(first.pid)
        with mock.patch.object(grade_context, "_VERIFIED", {}):
            grade_context.mark_daemon_verified(str(self.tree))
            self.assertTrue(grade_context.daemon_verified(str(self.tree)))
            second = self.start("daemon", "--daemon-id", "bbbb")
            self.record(second.pid)
            self.assertFalse(grade_context.daemon_verified(str(self.tree)))

    def test_what_cannot_be_read_is_no_identity_and_never_verified(self):
        self.assertIsNone(grade_context.daemon_identity(str(self.tree)))   # no daemon yet
        plain = self.start("no-id-flag")
        for document in ('{"pid": %d}' % plain.pid, "{", '{"pid": "1"}', '{"pid": true}', "[]"):
            self.info.parent.mkdir(parents=True, exist_ok=True)
            self.info.write_text(document)
            self.assertIsNone(grade_context.daemon_identity(str(self.tree)), document)
        with mock.patch.object(grade_context, "_VERIFIED", {}):
            grade_context.mark_daemon_verified(str(self.tree))
            self.assertFalse(grade_context.daemon_verified(str(self.tree)))


if __name__ == "__main__":
    unittest.main()
