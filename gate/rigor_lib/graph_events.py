"""What a Buck2 command of the graph engine ran, read from its own event log (#364, part (b)).

The in-process engine counts the actions of a build with `buck2 log what-ran`, one more `buck2` command per build. The
graph engine writes each build's event log as JSON lines (`--event-log <name>.json-lines.gz`, a format Buck2 infers from
the name) and reads it here, so counting costs no command. `what_ran` gives exactly the lines `buck2 log what-ran` prints
for the same log (`grade_build.what_ran`): one per action that ran a command, its identity (`<owner> (<configuration>)
(<category> <identifier>)`, the identifier left out when empty) and its executor, `cache` for an action-cache hit and
otherwise where its last command ran (`re` for the RE farm). Labels of the product cell are written for results
(`root//...`), as `grade_build.run_buck` writes Buck2's output. A log that is not there or not JSON lines is an internal
error: no count is ever guessed. selftest/grade_engine.sh compares this reading with `buck2 log what-ran` of the same logs.
"""

import gzip
import json

from rigor_lib import cells
from rigor_lib.errors import InternalError

SUFFIX = ".json-lines.gz"
CACHE = "cache"
_EXECUTORS = {"RemoteCommand": "re", "LocalCommand": "local", "OmittedLocalCommand": "local",
              "WorkerCommand": "worker", "WorkerInitCommand": "worker"}


def _identity(action):
    owner = action["key"]["owner"]
    name = action["name"]
    what = name["category"] + (" " + name["identifier"] if name.get("identifier") else "")
    target = owner.get("TargetLabel") if isinstance(owner, dict) else None
    if target is None:
        return "%s (%s)" % (json.dumps(owner, sort_keys=True), what)
    label = "%s:%s" % (target["label"]["package"], target["label"]["name"])
    return "%s (%s) (%s)" % (label, target["configuration"]["full_name"], what)


def _executor(command):
    kind = command["details"]["command_kind"]["command"]
    if not isinstance(kind, dict) or len(kind) != 1:
        raise InternalError("odd command in a Buck2 event log: %r" % (kind,))
    (name, value), = kind.items()
    if name == "RemoteCommand" and value.get("cache_hit") is True:
        return CACHE
    return _EXECUTORS.get(name, name)


def what_ran(path, cell):
    """[(identity, executor)] of every action of the log at `path` that ran a command, in the log's order."""
    lines = []
    try:
        with gzip.open(path, "rt", encoding="utf-8") as handle:
            for number, text in enumerate(handle):
                if number == 0:
                    continue   # the command's own header
                event = json.loads(text).get("Event")
                end = (event or {}).get("data", {}).get("SpanEnd")
                action = (end or {}).get("data", {}).get("ActionExecution")
                if action and action.get("commands"):
                    lines.append((cells.displayed(_identity(action), cell), _executor(action["commands"][-1])))
    except (OSError, EOFError, ValueError, KeyError, TypeError, AttributeError) as exc:
        raise InternalError("cannot read the Buck2 event log %s: %s: %s" % (path, type(exc).__name__, exc)) from exc
    return lines


def counts(lines):
    """(executed, cached) of `what_ran` lines."""
    cached = sum(1 for _, executor in lines if executor == CACHE)
    return len(lines) - cached, cached
