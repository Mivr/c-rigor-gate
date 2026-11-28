#!/usr/bin/env python3
"""The agent queue over the check backlog (docs/agents.md).

The backlog is the open GitHub issues labelled `check`. This tool decides, from the issues alone, which one an
unattended agent takes next. It only reads; agents change labels themselves with the REST calls in docs/agents.md.

    python3 -I tools/agents/queue.py coder      # the issue a coder run takes, as "<kind> <number>", or "none <why>"
    python3 -I tools/agents/queue.py reviewer   # the issue whose pull request a reviewer run takes, or "none <why>"
    python3 -I tools/agents/queue.py status     # counts per state and the next ten ready issues
    ... [--issues FILE]                         # read the issue list from a JSON file instead of GitHub (tests)
    ... [--repo OWNER/NAME] [--wip N] [--stale-hours H] [--now ISO]

An issue is READY when it is open, labelled `check`, carries none of the labels in HELD, and every issue listed
under its `## Depends on` heading is closed as completed. Ready issues are ordered by stage label (S0 first), then
by number.

A coder run takes, in this order: the oldest issue labelled `agent:rework`; an issue labelled `agent:coding` whose
claim is older than --stale-hours (a run that died); the first ready issue, unless --wip issues are already in
flight (`agent:coding`, `agent:review` or `agent:rework`). A reviewer run takes the oldest issue labelled
`agent:review`.

Stdlib only. GitHub is read through `gh api` (REST; GraphQL is not available to cloud sessions).
"""

import argparse
import datetime
import json
import re
import subprocess
import sys

CODING, REVIEW, REWORK, BLOCKED = "agent:coding", "agent:review", "agent:rework", "agent:blocked"
IN_FLIGHT = (CODING, REVIEW, REWORK)
# Labels that keep an issue out of the ready set. `owner-decision` issues wait for the owner by design.
HELD = ("owner-decision", BLOCKED) + IN_FLIGHT
DEPENDS = re.compile(r"^## Depends on[ \t]*\n(.*?)(?=^## |\Z)", re.S | re.M)
REF = re.compile(r"^- #(\d+)\b", re.M)
STAGE = re.compile(r"stage:S(\d+)\Z")


def fetch(repo):
    cmd = ["gh", "api", "--paginate", "--slurp", f"repos/{repo}/issues?state=all&labels=check&per_page=100"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit(f"queue.py: gh api failed: {(r.stderr or r.stdout).strip()[:300]}")
    return [issue for page in json.loads(r.stdout) for issue in page]


def labels(issue):
    return {entry["name"] for entry in issue.get("labels", [])}


def depends(issue):
    m = DEPENDS.search((issue.get("body") or "").replace("\r\n", "\n"))
    return [int(n) for n in REF.findall(m.group(1))] if m else []


def stage(issue):
    for name in labels(issue):
        m = STAGE.match(name)
        if m:
            return int(m.group(1))
    return 99


def done(issue):
    return issue["state"] == "closed" and issue.get("state_reason") in ("completed", None)


def classify(issues):
    """Return {state: [issue, ...]} for the open check issues. Each open issue lands in exactly one state."""
    issues = [i for i in issues if "pull_request" not in i and "check" in labels(i)]
    by_number = {i["number"]: i for i in issues}
    out = {"ready": [], "waiting": [], "owner-decision": [], CODING: [], REVIEW: [], REWORK: [], BLOCKED: []}
    for issue in sorted(issues, key=lambda i: (stage(i), i["number"])):
        if issue["state"] != "open":
            continue
        have = labels(issue)
        held = [name for name in (BLOCKED, REWORK, REVIEW, CODING, "owner-decision") if name in have]
        if held:
            out[held[0]].append(issue)
        elif all(n in by_number and done(by_number[n]) for n in depends(issue)):
            out["ready"].append(issue)
        else:
            out["waiting"].append(issue)
    return out


def parse_time(text):
    return datetime.datetime.fromisoformat(text.replace("Z", "+00:00"))


def coder_pick(states, wip, stale_hours, now):
    if states[REWORK]:
        return f"rework {min(states[REWORK], key=lambda i: i['updated_at'])['number']}"
    for issue in sorted(states[CODING], key=lambda i: i["updated_at"]):
        if (now - parse_time(issue["updated_at"])).total_seconds() > stale_hours * 3600:
            return f"takeover {issue['number']}"
    in_flight = sum(len(states[name]) for name in IN_FLIGHT)
    if in_flight >= wip:
        return f"none {in_flight} in flight, limit {wip}"
    if not states["ready"]:
        return "none no ready issue"
    return f"new {states['ready'][0]['number']}"


def reviewer_pick(states):
    if not states[REVIEW]:
        return "none no issue in review"
    return f"review {min(states[REVIEW], key=lambda i: i['updated_at'])['number']}"


def status(states):
    lines = [f"{name:15} {len(found)}" for name, found in states.items()]
    lines.append("next ready:")
    lines += [f"  #{i['number']} S{stage(i)} {i['title']}" for i in states["ready"][:10]]
    for name in IN_FLIGHT + (BLOCKED,):
        lines += [f"  {name} #{i['number']} (updated {i['updated_at']}) {i['title']}" for i in states[name]]
    return "\n".join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("command", choices=("coder", "reviewer", "status"))
    ap.add_argument("--repo", default="Mivr/c-rigor-gate")
    ap.add_argument("--issues", help="JSON file with the issue list (as the REST API returns it)")
    ap.add_argument("--wip", type=int, default=1)
    ap.add_argument("--stale-hours", type=float, default=4.0)
    ap.add_argument("--now", help="ISO time used for the stale check (default: the current time)")
    args = ap.parse_args(argv)
    if args.issues:
        with open(args.issues, encoding="utf-8") as f:
            issues = json.load(f)
    else:
        issues = fetch(args.repo)
    now = parse_time(args.now) if args.now else datetime.datetime.now(datetime.timezone.utc)
    states = classify(issues)
    if args.command == "coder":
        print(coder_pick(states, args.wip, args.stale_hours, now))
    elif args.command == "reviewer":
        print(reviewer_pick(states))
    else:
        print(status(states))
    return 0


if __name__ == "__main__":
    sys.exit(main())
