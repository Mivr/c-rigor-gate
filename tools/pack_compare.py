#!/usr/bin/env python3
"""Compare the results of two runs of the canary pack, gate by gate (#359): the evidence that a refactor of the grade
changes no result.

    python3 -I tools/pack_compare.py OLD NEW

OLD and NEW are each a kept pack scratch (`selftest/canaries.sh --keep`: `<canary>/grade/results/*.json` and the
`verdict.json` or `control.json` of each canary) or a tar of one. Every result file and verdict of the two runs is
compared after the fields that differ between any two runs of the same code are made equal:

  * `seconds`, `executed_actions`, `cached_actions` (the clock and the action cache);
  * `stderr_tail` (Buck2's timestamps, build ids, and which of several parallel failures it printed first);
  * the scratch directory's name (`rigor-canaries.XXXXXXXX`);
  * the commit ids of each canary's repository, built anew every run (`head`, `base`, `merge_base`, read from its
    `clone` result and its verdict's inputs), and the gate's own commit (`gate_sha`): each is replaced by its name
    wherever it appears;
  * the gate's own files in the `assemble` manifest (`gate/...`), which differ by construction when the gate changed,
    and `core_sha256`, the verdict's hash over those inputs.

Everything else must be equal: every finding, every status, every other metadata key, every verdict's core. Prints
the counts and every difference; exit 0 when there is none, 1 otherwise.
"""

import io
import json
import os
import re
import sys
import tarfile
from collections import Counter

VOLATILE = {"seconds", "executed_actions", "cached_actions", "stderr_tail", "core_sha256"}
COMMITS = ("head", "base", "merge_base", "gate_sha")
VERDICTS = ("verdict.json", "control.json")
_SCRATCH = re.compile(r"rigor-canaries\.[A-Za-z0-9_]+")


def _wanted(name):
    """A gate's result (`<canary>/.../results/<gate>.json`, outside any grading tree) or a canary's verdict."""
    parts = name.split("/")
    if "tree" in parts or "tree-witness" in parts or "judges" in parts:
        return False
    return (len(parts) >= 3 and parts[-2] == "results" and name.endswith(".json")) or \
        (len(parts) >= 2 and parts[-1] in VERDICTS)


def load(path):
    """{"<canary>/grade/results/<gate>.json" or "<canary>/verdict.json" (and the like): text} of a kept scratch or a
    tar of one."""
    files = {}
    if os.path.isdir(path):
        for directory, _, names in os.walk(path):
            for name in names:
                full = os.path.join(directory, name)
                relative = os.path.relpath(full, path).replace(os.sep, "/")
                if _wanted(relative):
                    with open(full, "rb") as handle:
                        files[relative] = handle.read().decode("utf-8")
        return files
    with tarfile.open(path) as tar:
        for member in tar.getmembers():
            name = member.name[2:] if member.name.startswith("./") else member.name
            if member.isfile() and _wanted(name):
                files[name] = tar.extractfile(member).read().decode("utf-8")
    return files


def commits(files, canary):
    """{commit id: "<name>"} of one canary's run, from its `clone` and `assemble` results and its verdict."""
    found = {}
    own = sorted(name for name in files if name.split("/")[0] == canary)
    sources = [json.loads(files[name]).get("metadata", {}) for name in own
               if name.endswith(("/results/clone.json", "/results/assemble.json"))]
    sources += [json.loads(files[name]).get("core", {}).get("inputs", {}) for name in own if name.endswith(VERDICTS)]
    for source in sources:
        for key in COMMITS:
            if isinstance(source.get(key), str) and source[key]:
                found[source[key]] = "<%s>" % key
    return found


def normalised(value, names):
    if isinstance(value, dict):
        out = {}
        for key, item in value.items():
            if key in VOLATILE:
                continue
            if key == "manifest" and isinstance(item, list):
                item = [entry for entry in item if not (isinstance(entry, list) and entry and
                                                        str(entry[0]).startswith("gate/"))]
            out[key] = normalised(item, names)
        return out
    if isinstance(value, list):
        return [normalised(item, names) for item in value]
    if isinstance(value, str):
        value = _SCRATCH.sub("rigor-canaries.<scratch>", value)
        for commit, name in names.items():
            value = value.replace(commit, name)
    return value


def compare(old, new):
    """(Counter of outcomes, [(file, why)] of every difference)."""
    stats, differences = Counter(), []
    canaries = sorted({name.split("/")[0] for name in set(old) | set(new)})
    for canary in canaries:
        old_names, new_names = commits(old, canary), commits(new, canary)
        for name in sorted(n for n in set(old) | set(new) if n.split("/")[0] == canary):
            kind = "verdict" if name.endswith(VERDICTS) else "result"
            if name not in old or name not in new:
                differences.append((name, "only in %s" % ("the old run" if name in old else "the new run")))
            elif old[name] == new[name]:
                stats[kind + " byte-identical"] += 1
            elif normalised(json.loads(old[name]), old_names) == normalised(json.loads(new[name]), new_names):
                stats[kind + " equal after normalising"] += 1
            else:
                stats[kind + " different"] += 1
                differences.append((name, "content"))
    stats["canaries"] = len(canaries)
    return stats, differences


def main(argv):
    if len(argv) != 2:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    stats, differences = compare(load(argv[0]), load(argv[1]))
    out = io.StringIO()
    for key in sorted(stats):
        out.write("%-34s %d\n" % (key, stats[key]))
    for name, why in differences:
        out.write("DIFFERENT %s: %s\n" % (name, why))
    sys.stdout.write(out.getvalue())
    return 1 if differences else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
