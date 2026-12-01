"""`canaries/measure.py --breakdown` (#356): which process is which, per grade, without running a pack."""

import importlib.util
import os
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
spec = importlib.util.spec_from_file_location("canary_measure", ROOT / "canaries" / "measure.py")
measure = importlib.util.module_from_spec(spec)
spec.loader.exec_module(measure)

SCRATCH = "/s/rigor-measure.x"
WORK = SCRATCH + "/rigor-canaries.y/nolint/grade"


def span(argv, start, end, cwd="/", pid=0, ppid=1):
    return measure.Span(measure.Seen(pid, ppid, argv, cwd, start), None, start, end)


def rigor(start, end, work=WORK, pid=10, ppid=1):
    canary = SCRATCH + "/rigor-canaries.y/nolint/"
    argv = ["python3", "-I", "-B", "/g/gate/rigor", "grade", "--product-repo", canary + "repo",
            "--work", work, "--out", canary + "verdict.json"]
    return span(argv, start, end, cwd="/g", pid=pid, ppid=ppid)


def client(args, start, end, pid, ppid=10, cwd=WORK + "/tree"):
    return span(["bash", cwd + "/gate/tools/buck2"] + args, start, end, cwd, pid, ppid)


def daemon(start, end, ident, pid=99, ppid=1, cwd=WORK + "/tree"):
    argv = ["buck2d[tree]", "--isolation-dir", "v2", "daemon", "--daemon-id", ident, "{}"]
    return span(argv, start, end, cwd, pid, ppid)


class Roles(unittest.TestCase):
    def test_the_wrapper_the_client_the_daemon_and_the_grade(self):
        self.assertEqual(measure.role(["bash", "/t/gate/tools/buck2", "build", "//x"]), ("client", ["build", "//x"]))
        self.assertEqual(measure.role(["/usr/local/bin/buck2", "uquery", "k"]), ("client", ["uquery", "k"]))
        self.assertEqual(measure.role(daemon(0, 1, "a").seen.argv)[0], "daemon")
        self.assertEqual(measure.role(rigor(0, 1).seen.argv)[0], "rigor")

    def test_helpers_are_not_buck2_commands(self):
        for argv in (["/usr/local/bin/buck2", "forkserver", "--fd", "3"], ["sha256sum", "/usr/local/bin/buck2"],
                     ["git", "clone"], ["python3", "canaries/runner.py", "--only", "grade"], []):
            self.assertEqual(measure.role(argv)[0], None, argv)

    def test_labels_name_the_subcommand(self):
        self.assertEqual(measure.label(["build", "--keep-going", "//a:b"]), "build")
        self.assertEqual(measure.label(["log", "what-ran", "/p"]), "log what-ran")
        self.assertEqual(measure.label(["kill"]), "kill")
        self.assertEqual(measure.label([]), "?")


class Grades(unittest.TestCase):
    def test_a_process_belongs_to_the_grade_its_cwd_or_arguments_name(self):
        self.assertEqual(measure.grade_of(client(["kill"], 0, 1, 2).seen, [SCRATCH]), "nolint/grade")
        self.assertEqual(measure.grade_of(rigor(0, 1).seen, [SCRATCH]), "nolint/grade")
        control = rigor(0, 1, SCRATCH + "/rigor-canaries.y/nolint/control").seen
        self.assertEqual(measure.grade_of(control, [SCRATCH]), "nolint/control")

    def test_the_runner_and_the_product_repo_belong_to_no_grade(self):
        repo = span(["git", "commit"], 0, 1, cwd=SCRATCH + "/rigor-canaries.y/nolint/repo").seen
        self.assertIsNone(measure.grade_of(repo, [SCRATCH]))
        self.assertIsNone(measure.grade_of(span(["git"], 0, 1, cwd="/s/other/a/grade").seen, [SCRATCH]))

    def test_one_grade_split_into_prepare_commands_and_judges(self):
        persist = ["/usr/local/bin/buck2", "debug", "persist-event-logs", "--manifold-name", "x"]
        spans = [rigor(100.0, 110.0), rigor(101.0, 101.0, pid=11, ppid=10),
                 daemon(102.0, 102.0, "a", 98, 20), daemon(102.0, 109.0, "a"), daemon(105.0, 108.0, "b"),
                 client(["uquery", "k"], 102.0, 104.0, 20), client(["uquery", "k"], 102.0, 102.1, 21, ppid=20),
                 span(persist, 102.5, 109.5, WORK + "/tree", 24, 20),
                 client(["build", "//..."], 103.5, 106.0, 22), client(["kill"], 108.0, 109.0, 23),
                 span(["git", "clone"], 100.5, 101.0, cwd=WORK + "/src", pid=30)]
        grades = measure.group(spans, [SCRATCH])
        self.assertEqual(list(grades), ["nolint/grade"])
        row = measure.times(grades["nolint/grade"])
        self.assertEqual([item.label for item in row["commands"]], ["uquery", "build", "kill"])
        self.assertEqual(row["daemons"], 2)
        self.assertAlmostEqual(row["wall"], 10.0)
        self.assertAlmostEqual(row["prepare"], 2.0)
        self.assertAlmostEqual(row["buck2"], 5.0)
        self.assertAlmostEqual(row["judges"], 3.0)

    def test_without_the_grade_process_a_subshell_of_a_command_is_not_a_command(self):
        spans = [client(["uquery", "k"], 1.0, 2.0, 20), client(["uquery", "k"], 1.0, 1.1, 21, ppid=20)]
        row = measure.times(measure.group(spans, [SCRATCH])["nolint/grade"])
        self.assertEqual((len(row["commands"]), row["wall"], row["prepare"]), (1, 1.0, 0.0))

    def test_a_daemon_without_an_id_counts_once_per_process(self):
        self.assertEqual(measure.daemon_id(["buck2", "daemon"]), "buck2 daemon")
        self.assertEqual(measure.daemon_id(["buck2", "daemon", "--daemon-id", "u"]), "u")

    def test_a_grade_that_never_reached_buck2_is_all_prepare(self):
        row = measure.times(measure.group([rigor(0.0, 4.0)], [SCRATCH])["nolint/grade"])
        self.assertEqual((row["prepare"], row["buck2"], row["judges"], row["commands"]), (4.0, 0.0, 0.0, []))


class Sampling(unittest.TestCase):
    def test_the_trace_records_this_process_once_with_its_start(self):
        trace = measure.Trace(SCRATCH)
        stat = measure.read_stat(os.getpid())
        trace.see(os.getpid(), stat[0], stat[3], 50.0)
        trace.see(os.getpid(), stat[0], stat[3], 60.0)
        [seen] = trace.spans()
        self.assertEqual((seen.seen.pid, seen.end), (os.getpid(), 60.0))
        self.assertLess(abs(time.time() - seen.start), 3600)
        self.assertTrue(seen.seen.argv)


if __name__ == "__main__":
    unittest.main()
