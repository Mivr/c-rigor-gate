#!/usr/bin/env python3
"""Grade the canary pack with both engines of `rigor grade` and compare every result (#364). Stdlib only.

    python3 -I tools/engine_compare.py [--keep] [--engines A,B] [runner arguments ...]

Runs `canaries/runner.py --keep --engine A` and then `--engine B` (default `inprocess,graph`) with the same runner
arguments (`--jobs 8 --only control`, `--select FILE`, `--root tripwires`, ...), both under one scratch directory, so
that their paths differ only in the scratch name `tools/pack_compare.py` makes equal. Then compares the two packs with
`tools/pack_compare.py`: every result file and verdict of every canary must be equal apart from what differs between
any two runs of the same code (its docstring). Exit 0 when both packs pass and nothing differs; 1 otherwise; 2 on bad
arguments. Needs the farm (it grades): run it in the farm validator's image. The packs are removed unless `--keep`.

Part (b) of #364 and the farm rerun it after each change of the graph engine (docs/grade.md "Engines").
"""

import argparse
import glob
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINES = ("inprocess", "graph")


def _writable(function, path, _info):
    """rmtree's retry for the read-only files and directories a grade leaves (`grade_context.remove_tree`)."""
    os.chmod(os.path.dirname(path), 0o755)
    if os.path.lexists(path) and not os.path.islink(path):
        os.chmod(path, 0o755)
    function(path)


def run_pack(engine, scratch, runner_args):
    """(exit code of the runner, its kept pack directory) of one pack graded with `engine` under `scratch`."""
    before = set(glob.glob(os.path.join(scratch, "rigor-canaries.*")))
    log = os.path.join(scratch, "pack-%s.log" % engine)
    command = [sys.executable, "-I", "-B", os.path.join(ROOT, "canaries", "runner.py"), "--keep", "--engine", engine]
    with open(log, "w", encoding="utf-8") as out:
        code = subprocess.run(command + runner_args, cwd=ROOT, stdout=out, stderr=subprocess.STDOUT,
                              env=dict(os.environ, TMPDIR=scratch), check=False).returncode
    made = sorted(set(glob.glob(os.path.join(scratch, "rigor-canaries.*"))) - before)
    with open(log, encoding="utf-8", errors="replace") as handle:
        tail = handle.read().splitlines()[-3:]
    print("engine %-9s exit %d: %s" % (engine, code, " / ".join(tail)), flush=True)
    return code, made[0] if len(made) == 1 else None


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--keep", action="store_true", help="leave both packs (and the logs) in the scratch directory")
    parser.add_argument("--engines", default=",".join(ENGINES), help="the two engines, A,B (default %(default)s)")
    args, runner_args = parser.parse_known_args(argv)
    engines = args.engines.split(",")
    if len(engines) != 2 or any(engine not in ENGINES for engine in engines):
        print("--engines wants two of %s" % ", ".join(ENGINES), file=sys.stderr)
        return 2
    if "--keep" in runner_args or "--engine" in runner_args:
        print("--keep and --engine are this tool's", file=sys.stderr)
        return 2
    scratch = tempfile.mkdtemp(prefix="engine-compare.", dir=os.environ.get("TMPDIR", "/var/tmp"))
    try:
        packs = [run_pack(engine, scratch, runner_args) for engine in engines]
        if any(code != 0 or pack is None for code, pack in packs):
            print("FAIL: a pack did not pass (logs: %s)" % scratch, file=sys.stderr)
            return 1
        compared = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "pack_compare.py"),
                                   packs[0][1], packs[1][1]], check=False)
        print("engines %s and %s: %s" % (engines[0], engines[1], "equal" if compared.returncode == 0 else "DIFFERENT"))
        return 0 if compared.returncode == 0 else 1
    finally:
        if args.keep:
            print("kept: %s" % scratch)
        else:
            shutil.rmtree(scratch, onerror=_writable)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
