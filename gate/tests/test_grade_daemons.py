"""#357: a grading tree keeps one Buck2 daemon from its first command to the end of the grade.

No gate stops the daemon of a tree another gate still builds in: the head tree's daemon is stopped once, when the
grade hands over to the witness tree (`grade_witness._head_layout`, its last command), and `grade.run` stops both at
the end. Each stop costs the next command a fresh daemon (about 0.5 s and the prelude analysis again) and, in an
uncached grade, a second toolchain verification. The measured counts are in docs/grade.md, "Daemons"."""

import ast
import subprocess
import sys
import time
import unittest
from types import SimpleNamespace
from unittest import mock

from rigor_lib import grade_context, grade_witness
from tests.helpers import GATE_DIR, TempDirTestCase

LIBRARY = GATE_DIR / "rigor_lib"
# module -> the functions that may stop a daemon
ALLOWED = {
    "grade.py": {"run"},                      # the end of the grade: both trees
    "grade_context.py": {"prepare_work"},     # a work directory left by an earlier run
    "grade_witness.py": {"_head_layout"},     # the head tree's last command, before the witness tree starts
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
                    mock.patch("rigor_lib.grade_context.kill_daemon") as kill:
                if isinstance(outcome, Exception):
                    with self.assertRaises(RuntimeError):
                        grade_witness._head_layout(g)
                else:
                    self.assertEqual(grade_witness._head_layout(g), "layout")
            self.assertEqual(read.call_args.args[1].tree, "/w/tree")
            kill.assert_called_once_with("/w/tree")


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
# `tools/buck2 kill` that asks the daemon to stop and returns at once, before it exited.
FAKE_BUCK2 = '#!/bin/bash\n[ "$1" = kill ] && kill -TERM "$(cat daemon.pid)"\nexit 0\n'


class StopWaits(TempDirTestCase):
    def daemon(self, tree):
        cwd = tree / "buck-out" / "v2"
        cwd.mkdir(parents=True)
        child = subprocess.Popen([sys.executable, "-I", "-c", SLOW_DAEMON], cwd=cwd, stdout=subprocess.PIPE)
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


if __name__ == "__main__":
    unittest.main()
