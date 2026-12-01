#!/usr/bin/env python3
"""Record golden judge cases (#359) from a kept grade: `gate/tests/fixtures/judges/<case>/`.

    python3 -I tools/judge_cases.py --work SCRATCH/<canary>/grade --case CASE --gate G [--gate G2 ...]
            --third-party PATH_IN_MANIFESTS [--prefix-from PATH_IN_MANIFESTS]

SCRATCH is a canary scratch kept by `canaries/runner.py --keep`; its `judges/<gate>.json` manifests name absolute paths
of the machine that graded (`--prefix-from` names the --work they were written under). Every file a manifest names is copied
into the case at its path under the grade's `--work` (`facts/000.json`, `inputs/product/policy.toml`, ...); the
third-party lists into `third_party/`; of the grading tree only the product files the judge's plan names. The manifest
is rewritten with relative paths as `manifests/<gate>.json`, and the judge's result as `expected/<gate>.json` (outputs
as `outputs/<gate>.<name>`). The result must equal the grade's own `results/<gate>.json` in its findings, and its
metadata must be part of the grade's (the rest is the driver's); otherwise nothing is written.
"""

import argparse
import json
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "gate"))

from rigor_lib import facts_third_party, jsonio, judge_cmd, judge_io  # noqa: E402

CASES = os.path.join(ROOT, "gate", "tests", "fixtures", "judges")
LISTS = {facts_third_party.ALLOWED_FILE, facts_third_party.TEST_ALLOWED_FILE, facts_third_party.PREFIXES_FILE,
         facts_third_party.LIFETIME_EXPORTS_FILE, facts_third_party.LIFETIME_TYPES_FILE,
         facts_third_party.REGISTRATION_FILE}


def tree_files(work, gate, manifest):
    """The product files of the grading tree the judge of `gate` reads (from its plan)."""
    plan = jsonio.strict_loads(jsonio.read_bytes(manifest["plan"].replace(manifest["_from"], work)))
    if gate == "decoupling":
        return plan["product_paths"]
    if gate == "structure":
        return [relative for module in plan["header_only"] for _, relative in module["headers"]]
    raise SystemExit("%s: no rule for the tree role" % gate)


def copy_lists(source, target):
    for directory, _, files in os.walk(source):
        for name in sorted(files):
            if name in LISTS:
                path = os.path.join(directory, name)
                copy_file(path, os.path.join(target, os.path.relpath(path, source)))


def copy_file(source, destination):
    """Copy the bytes only (the grade leaves some files read-only); a file another gate of the case copied stays."""
    if not os.path.isfile(destination):
        os.makedirs(os.path.dirname(destination), exist_ok=True)
        shutil.copyfile(source, destination)


def copy_path(source, destination):
    if os.path.isdir(source):
        os.makedirs(destination, exist_ok=True)
        for directory, _, files in os.walk(source):
            for name in sorted(files):
                path = os.path.join(directory, name)
                copy_file(path, os.path.join(destination, os.path.relpath(path, source)))
    elif os.path.isfile(source):
        copy_file(source, destination)


def relative_inputs(args, gate, case):
    """{role: path relative to the case} of the grade's manifest of `gate`, with every file copied into the case."""
    document = jsonio.strict_loads(jsonio.read_bytes(os.path.join(args.work, "judges", gate + ".json")))
    graded_work = args.prefix_from or args.work
    inputs = {}
    for role, path in sorted(document["inputs"].items()):
        if path is None:
            inputs[role] = None
        elif path == args.third_party:
            copy_lists(os.path.join(ROOT, "third_party"), os.path.join(case, "third_party"))
            inputs[role] = "third_party"
        elif path == graded_work or path.startswith(graded_work + "/"):
            relative = os.path.relpath(path, graded_work)
            here = os.path.join(args.work, relative)
            if role == "tree":
                for name in tree_files(args.work, gate, dict(document["inputs"], _from=graded_work)):
                    copy_path(os.path.join(here, name), os.path.join(case, relative, name))
            else:
                copy_path(here, os.path.join(case, relative))
            inputs[role] = relative
        else:
            raise SystemExit("%s: %s names %s, outside the grade" % (gate, role, path))
    return inputs


def contained(small, big):
    if isinstance(small, dict):
        return isinstance(big, dict) and all(k in big and contained(v, big[k]) for k, v in small.items())
    return small == big


def record(args, gate, case):
    inputs = relative_inputs(args, gate, case)
    manifest_bytes = judge_io.manifest_bytes(gate, inputs)
    manifest = judge_io.parse_manifest(manifest_bytes, case)
    result, outputs = judge_io.judge(judge_cmd.BY_GATE[gate], manifest)
    graded = json.loads(jsonio.read_bytes(os.path.join(args.work, "results", gate + ".json")))
    mine = json.loads(result.to_json_bytes())
    if mine["findings"] != graded["findings"] or not contained(mine["metadata"], graded["metadata"]):
        raise SystemExit("%s: the judge's result is not the grade's:\n%s\n%s" % (gate, mine, graded))
    for directory, name, data in [("manifests", gate + ".json", manifest_bytes),
                                  ("expected", gate + ".json", result.to_json_bytes())] + [
            ("outputs", "%s.%s" % (gate, key), value) for key, value in sorted(outputs.items())]:
        os.makedirs(os.path.join(case, directory), exist_ok=True)
        with open(os.path.join(case, directory, name), "wb") as handle:
            handle.write(data)
    print("%s %s: %s, %d findings" % (os.path.basename(case), gate, result.status, len(result.findings)))


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--work", required=True, help="the grade's --work, as kept")
    parser.add_argument("--case", required=True, help="the case name under gate/tests/fixtures/judges")
    parser.add_argument("--gate", action="append", required=True)
    parser.add_argument("--prefix-from", help="the --work path the manifests name (default: --work)")
    parser.add_argument("--third-party", required=True, help="the third_party path the manifests name")
    args = parser.parse_args(argv)
    args.work = os.path.abspath(args.work)
    case = os.path.join(CASES, args.case)
    for gate in args.gate:
        record(args, gate, case)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
