"""#357: a grading tree keeps one Buck2 daemon from its first command to the end of the grade.

No gate stops the daemon of a tree another gate still builds in: the head tree's daemon is stopped once, when the
grade hands over to the witness tree (`grade_witness._head_layout`, its last command), and `grade.run` stops both at
the end. Each stop costs the next command a fresh daemon (about 0.5 s and the prelude analysis again) and, in an
uncached grade, a second toolchain verification. The measured counts are in docs/grade.md, "Daemons"."""

import ast
import unittest
from types import SimpleNamespace
from unittest import mock

from rigor_lib import grade_witness
from tests.helpers import GATE_DIR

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


if __name__ == "__main__":
    unittest.main()
