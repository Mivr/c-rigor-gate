"""Tests for tools/agents/queue.py: which backlog issue an unattended agent takes next."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
TOOL = ROOT / "tools" / "agents" / "queue.py"
NOW = "2026-12-01T12:00:00Z"


def issue(number, *names, state="open", reason=None, deps=(), updated="2026-12-01T11:00:00Z", pr=False):
    body = "## Check\ntext\n\n## Depends on\n" + "".join(f"- #{n} (title)\n" for n in deps) + "\n## Limits\n#999\n"
    out = {"number": number, "title": f"t{number}", "state": state, "state_reason": reason, "updated_at": updated,
           "body": body if deps else "## Check\nmentions #999 only in prose\n",
           "labels": [{"name": n} for n in ("check",) + names]}
    if pr:
        out["pull_request"] = {}
    return out


class QueueTest(unittest.TestCase):
    def run_tool(self, command, issues, *extra):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "issues.json"
            path.write_text(json.dumps(issues))
            r = subprocess.run([sys.executable, "-I", "-B", str(TOOL), command, "--issues", str(path), "--now", NOW,
                                *extra], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout.strip()

    def test_lowest_stage_then_lowest_number(self):
        issues = [issue(50, "stage:S1"), issue(41, "stage:S0"), issue(40, "stage:S0")]
        self.assertEqual(self.run_tool("coder", issues), "new 40")

    def test_owner_decision_and_blocked_are_never_taken(self):
        issues = [issue(31, "stage:S0", "owner-decision"), issue(32, "stage:S0", "agent:blocked"),
                  issue(33, "stage:S2")]
        self.assertEqual(self.run_tool("coder", issues), "new 33")

    def test_dependency_must_be_closed_as_completed(self):
        base = [issue(40, "stage:S0", deps=(35, 36)), issue(36, "stage:S0", state="closed", reason="completed")]
        self.assertEqual(self.run_tool("coder", base + [issue(35, "stage:S3", "owner-decision")]),
                         "none no ready issue")
        self.assertEqual(self.run_tool("coder", base + [issue(35, state="closed", reason="not_planned")]),
                         "none no ready issue")
        self.assertEqual(self.run_tool("coder", base + [issue(35, state="closed", reason="completed")]), "new 40")

    def test_dependency_outside_the_backlog_blocks(self):
        self.assertEqual(self.run_tool("coder", [issue(40, "stage:S0", deps=(7,))]), "none no ready issue")

    def test_only_the_depends_section_counts(self):
        # "#999" appears in prose and in a later section; neither is a dependency.
        self.assertEqual(self.run_tool("coder", [issue(40, "stage:S0")]), "new 40")
        issues = [issue(41, "stage:S0", deps=(40,)), issue(40, state="closed", reason="completed")]
        self.assertEqual(self.run_tool("coder", issues), "new 41")

    def test_work_in_progress_limit(self):
        issues = [issue(40, "stage:S0", "agent:review"), issue(41, "stage:S0")]
        self.assertEqual(self.run_tool("coder", issues), "none 1 in flight, limit 1")
        self.assertEqual(self.run_tool("coder", issues, "--wip", "2"), "new 41")

    def test_rework_first_then_stale_claim(self):
        stale = issue(40, "stage:S0", "agent:coding", updated="2026-12-01T06:00:00Z")
        fresh = issue(42, "stage:S0", "agent:coding", updated="2026-12-01T11:30:00Z")
        rework = issue(41, "stage:S0", "agent:rework")
        self.assertEqual(self.run_tool("coder", [stale, rework, issue(43, "stage:S0")]), "rework 41")
        self.assertEqual(self.run_tool("coder", [stale, issue(43, "stage:S0")]), "takeover 40")
        self.assertEqual(self.run_tool("coder", [fresh, issue(43, "stage:S0")]), "none 1 in flight, limit 1")

    def test_reviewer_takes_the_oldest_in_review(self):
        issues = [issue(40, "agent:review", updated="2026-12-01T10:00:00Z"),
                  issue(41, "agent:review", updated="2026-12-01T09:00:00Z"), issue(42, "stage:S0")]
        self.assertEqual(self.run_tool("reviewer", issues), "review 41")
        self.assertEqual(self.run_tool("reviewer", [issue(42, "stage:S0")]), "none no issue in review")

    def test_pull_requests_and_closed_issues_are_ignored(self):
        issues = [issue(40, "stage:S0", pr=True), issue(41, "stage:S0", state="closed", reason="completed")]
        self.assertEqual(self.run_tool("coder", issues), "none no ready issue")

    def test_status_counts_each_open_issue_once(self):
        issues = [issue(40, "stage:S0"), issue(41, "stage:S0", "owner-decision", "agent:blocked"),
                  issue(42, "stage:S0", deps=(41,))]
        out = self.run_tool("status", issues)
        self.assertIn("ready           1", out)
        self.assertIn("waiting         1", out)
        self.assertIn("agent:blocked   1", out)
        self.assertIn("owner-decision  0", out)


if __name__ == "__main__":
    unittest.main()
