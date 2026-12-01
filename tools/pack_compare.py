#!/usr/bin/env python3
"""Compare the results of two runs of the canary pack, gate by gate (#359): the evidence that a refactor of the grade
changes no result.

    python3 -I tools/pack_compare.py OLD NEW

OLD and NEW are each a kept pack scratch (`selftest/canaries.sh --keep`: `<canary>/grade/results/*.json` and the
`verdict.json` or `control.json` of each canary) or a tar of one. Both must hold the same canaries and the same files,
and at least one canary; anything else is exit 1. Every result file and verdict is then compared, after making equal
exactly what differs between any two runs of the same code, in exactly these places:

  * in a result: under `metadata`, at any depth, the keys `seconds`, `executed_actions`, `cached_actions` (the clock
    and the action cache) and `stderr_tail` (Buck2's timestamps, build ids, and which of several parallel failures it
    printed first), and the scratch directory's name (`rigor-canaries.XXXXXXXX`) in any string; in the result of
    `assemble`, the gate's own files (`gate/...`) in `metadata.manifest`, which differ by construction when the gate
    changed;
  * in a verdict: the same keys under `metadata` at any depth, the gate's own files in
    `metadata.gate_metadata.assemble.manifest`, and `core_sha256` (a hash over `core`, whose inputs hold the commits);
  * everywhere: the commit ids of each canary's repository, built anew every run (`head`, `base`, `merge_base`, read
    per grade from its `clone` and `assemble` results and its verdict's inputs), and the gate's own commit
    (`gate_sha`), each replaced by its name. A grade must hold one id per name: two different ids for one name (a
    verdict that binds another head than the grade cloned) are a difference, never made equal (#403).

Nothing else is touched: `gate`, `status`, every finding and the verdict's `core` must be equal apart from the commit
ids. Prints the counts and every difference; exit 0 when there is none, 1 otherwise.
"""

import io
import json
import os
import re
import sys
import tarfile
from collections import Counter

VOLATILE = {"seconds", "executed_actions", "cached_actions", "stderr_tail"}
COMMITS = ("head", "base", "merge_base", "gate_sha")
VERDICTS = ("verdict.json", "control.json")
GRADE_OF_VERDICT = {"verdict.json": "grade", "control.json": "control"}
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


def grade_of(name):
    """The grade a file belongs to: `<canary>/<grade>/results/...` and `<canary>/verdict.json` (grade `grade`) or
    `<canary>/control.json` (grade `control`). A canary may hold several grades (`hist-selftest`)."""
    parts = name.split("/")
    if len(parts) == 2:
        return parts[0], GRADE_OF_VERDICT[parts[1]]
    return parts[0], parts[1]


def commits(files, grade):
    """({commit id: "<name>"}, [conflicts]) of one grade of a run, from its `clone` and `assemble` results and its
    verdict's inputs. Each name must have one id in a grade: a second, different id (a verdict that binds another head
    than the grade cloned) is a conflict, never made equal."""
    own = sorted(name for name in files if grade_of(name) == grade)
    sources = [(name, json.loads(files[name]).get("metadata", {})) for name in own
               if name.endswith(("/results/clone.json", "/results/assemble.json"))]
    sources += [(name, json.loads(files[name]).get("core", {}).get("inputs", {})) for name in own
                if name.endswith(VERDICTS)]
    ids, conflicts = {}, []
    for name, source in sources:
        for key in COMMITS:
            value = source.get(key)
            if not isinstance(value, str) or not value:
                continue
            if key in ids and ids[key] != value:
                conflicts.append("%s: %s is %s, but %s elsewhere in the grade" % (name, key, value, ids[key]))
                continue
            ids[key] = value
    return {value: "<%s>" % key for key, value in ids.items()}, conflicts


def _named(value, names):
    """`value` with the commit ids replaced by their names, everywhere; nothing dropped."""
    if isinstance(value, dict):
        return {key: _named(item, names) for key, item in value.items()}
    if isinstance(value, list):
        return [_named(item, names) for item in value]
    if isinstance(value, str):
        for commit, name in names.items():
            value = value.replace(commit, name)
    return value


def _without_volatile(metadata):
    """Metadata without the VOLATILE keys, at any depth, and with the scratch directory's name made equal."""
    if isinstance(metadata, dict):
        return {key: _without_volatile(item) for key, item in metadata.items() if key not in VOLATILE}
    if isinstance(metadata, list):
        return [_without_volatile(item) for item in metadata]
    if isinstance(metadata, str):
        return _SCRATCH.sub("rigor-canaries.<scratch>", metadata)
    return metadata


def _product_manifest(manifest):
    """An `assemble` manifest without the gate's own files."""
    if not isinstance(manifest, list):
        return manifest
    return [entry for entry in manifest if not (isinstance(entry, list) and entry and str(entry[0]).startswith("gate/"))]


def normalised(document, names, verdict=False):
    """A result or verdict with only the run-dependent fields made equal (the module docstring lists them)."""
    document = _named(document, names)
    if not isinstance(document, dict):
        return document
    out = dict(document)
    if verdict:
        out.pop("core_sha256", None)
    metadata = out.get("metadata")
    if isinstance(metadata, dict):
        metadata = _without_volatile(metadata)
        if verdict:
            assemble = metadata.get("gate_metadata", {}).get("assemble")
            if isinstance(assemble, dict) and "manifest" in assemble:
                metadata["gate_metadata"]["assemble"] = dict(assemble, manifest=_product_manifest(assemble["manifest"]))
        elif out.get("gate") == "assemble" and "manifest" in metadata:
            metadata["manifest"] = _product_manifest(metadata["manifest"])
        out["metadata"] = metadata
    return out


class Refused(Exception):
    """The two runs cannot be compared: one is empty, or they hold different canaries."""


def compare(old, new):
    """(Counter of outcomes, [(file, why)] of every difference). Refused when a run holds no canary or the two runs
    hold different canaries."""
    old_canaries = {name.split("/")[0] for name in old}
    new_canaries = {name.split("/")[0] for name in new}
    if not old_canaries or not new_canaries:
        raise Refused("a run holds no canary: %s" % ("the old run" if not old_canaries else "the new run"))
    if old_canaries != new_canaries:
        raise Refused("the runs hold different canaries: only in the old run %s, only in the new run %s"
                      % (sorted(old_canaries - new_canaries), sorted(new_canaries - old_canaries)))
    stats, differences = Counter(), []
    names = {}
    for side, files in (("old", old), ("new", new)):
        for grade in sorted({grade_of(name) for name in files}):
            names[side, grade], conflicts = commits(files, grade)
            differences.extend(("%s/%s" % grade, "the %s run: %s" % (side, why)) for why in conflicts)
    for name in sorted(set(old) | set(new)):
        grade = grade_of(name)
        verdict = name.endswith(VERDICTS)
        kind = "verdict" if verdict else "result"
        if name not in old or name not in new:
            differences.append((name, "only in %s" % ("the old run" if name in old else "the new run")))
        elif old[name] == new[name]:
            stats[kind + " byte-identical"] += 1
        elif normalised(json.loads(old[name]), names["old", grade], verdict) == \
                normalised(json.loads(new[name]), names["new", grade], verdict):
            stats[kind + " equal after normalising"] += 1
        else:
            stats[kind + " different"] += 1
            differences.append((name, "content"))
    stats["canaries"] = len(old_canaries)
    return stats, differences


def main(argv):
    if len(argv) != 2:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    try:
        stats, differences = compare(load(argv[0]), load(argv[1]))
    except Refused as exc:
        print("pack_compare: refused: %s" % exc, file=sys.stderr)
        return 1
    out = io.StringIO()
    for key in sorted(stats):
        out.write("%-34s %d\n" % (key, stats[key]))
    for name, why in differences:
        out.write("DIFFERENT %s: %s\n" % (name, why))
    sys.stdout.write(out.getvalue())
    return 1 if differences else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
