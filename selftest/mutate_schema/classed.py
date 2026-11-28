#!/usr/bin/env python3
"""Which mutants a schema report classes, against the mutants v1 runs (selftest/mutate_schema.sh; stdlib only).

    classed.py V1_REPORT SCHEMA_REPORT

`ran`: the mutants v1 runs (its report has runs for them); `classed`: the mutants with a final class in the schema
report. Every mutant v1 runs must have a class. With `standalone = "all"` (v1 decides over every mutant) the two sets
are equal. With "unsettled" (T143) `classed - ran` must be exactly the set computed here, from the reports' own fields,
each mutant for a stated reason:

* killed without a standalone compile: the schema killed it (killed-assert, killed-limit, killed-crash) and it has no
  `standalone` entry, so v1's verdict (unviable, equivalent, duplicate) was never decided for it;
* live among the unsettled: it was compiled standalone and found `live`, with the object v1 compiled, and v1 calls it
  a duplicate only because of an earlier mutant of its source with the same -O2 object that the schema settled (it
  has no standalone compile), so the decision among the unsettled mutants did not see that twin.

A mutant in `classed - ran` for no stated reason, or a reason given to a mutant outside `classed - ran`, fails.
Not for `confirm = "none"`, where mutants outside the schema stay unclassified by design.
"""

import json
import sys

KILLS = ("killed-assert", "killed-limit", "killed-crash")


def reasons(v1, schema):
    """{id: reason} for the mutants v1 does not run that the schema report classes."""
    by_id = {m["id"]: m for m in schema["mutants"]}
    found = {}
    for position, old in enumerate(v1["mutants"]):
        mine = by_id[old["id"]]
        if old["runs"] or "class" not in mine:
            continue
        if "standalone" not in mine and mine["class"] in KILLS:
            found[old["id"]] = "killed without a standalone compile"
        elif mine.get("standalone", {}).get("v1") == "live" and old["compile"]["status"] == "ok" \
                and mine["standalone"]["hash"] == old["compile"]["hash"]:
            twins = [t["id"] for t in v1["mutants"][:position]
                     if t["file"] == old["file"] and t["compile"]["status"] == "ok"
                     and t["compile"]["hash"] == old["compile"]["hash"] and "standalone" not in by_id[t["id"]]]
            if twins:
                found[old["id"]] = "live among the unsettled: its earlier twin %s was settled by the schema" % twins[0]
    return found


def main():
    v1, schema = (json.load(open(path, encoding="utf-8")) for path in sys.argv[1:3])
    summary = schema["summary"]
    if summary["confirm_mode"] == "none":
        sys.exit("classed.py: not for confirm = \"none\"")
    ran = {m["id"] for m in v1["mutants"] if m["runs"]}
    classed = {m["id"] for m in schema["mutants"] if "class" in m}
    if not ran or ran - classed:
        sys.exit("classed.py: %s: mutants v1 runs without a class: %s" % (schema["label"], sorted(ran - classed)))
    if summary["standalone_mode"] == "all":
        if classed != ran:
            sys.exit("classed.py: %s (standalone = all): classed but not run by v1: %s" % (schema["label"], sorted(classed - ran)))
        print("    %s: the %d mutants v1 runs are the classed ones" % (schema["label"], len(ran)))
        return
    found = reasons(v1, schema)
    if set(found) != classed - ran:
        sys.exit("classed.py: %s: classed, not run by v1, for no stated reason: %s; a reason without that: %s" % (
            schema["label"], sorted(classed - ran - set(found)), sorted(set(found) - (classed - ran))))
    count = {}
    for why in found.values():
        key = why.split(":")[0]
        count[key] = count.get(key, 0) + 1
    print("    %s: %d run by v1, all classed; %d more classed: %s" % (schema["label"], len(ran), len(found), count))


if __name__ == "__main__":
    main()
