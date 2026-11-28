#!/usr/bin/env python3
"""Measurement helpers of the schema engine against v1 (T124, T142). Python 3 stdlib only. Not part of any gate.

    schema_measure.py package --buck BUCK2 --cwd TREE [--name N] [--batch N] [--confirm MODE] MODULE...
        Print the BUCK text of a package that holds, for every MODULE label (`//lib/ds/fmap:fmap`), a `c_mutants`
        target `<N>_v1` and a `c_mutants_schema` target `<N>_schema` over the tests `rigor grade` gives the
        module (the `c_test`s of its own package that list it in `deps`) and the libraries those tests link (as
        `grade_mutants._link_deps`: the closure, a library before the ones it depends on). The targets are queried
        with `BUCK2 uquery` in TREE (a product tree with this gate as its `gate` cell).
    schema_measure.py stats --buck BUCK2 --cwd DIR LOG.pb.zst...
        For each event log: the executed actions (a command ran, no cache hit; actions of the `toolchains` cell,
        the fetched compiler and sysroot, are left out), the sum of their wall time and of their execution time, and
        the same per stage. A stage is the action category, with the v1-path `mutant_run` actions of a schema
        target split by their identifier into `baseline` and `confirm`.
    schema_measure.py v1-split --buck BUCK2 --cwd DIR [--jobs N] [--target SUBSTRING] [--tool TOOL.PY] LOG.pb.zst
        Where the time of v1's `mutant_run` actions goes. Every `tool.py linkrun-batch` command the log says was
        executed (of the targets whose label contains SUBSTRING) is run again, in DIR, with its record files written
        to a scratch directory instead of the build's, and with timers around what `tool.py` does: links, runs, and
        the runs it stopped at its limit. `tool.py` itself is used unchanged (its functions are wrapped, not edited).
        Prints the sums per target. The commands are replayed N at a time (default 1). `--tool` names the `tool.py` to
        replay with, when the one the build used has been rebuilt since.
"""

import argparse
import concurrent.futures
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
import time


def uquery(buck, cwd, query, attributes):
    command = [buck, "uquery", query, "--json"]
    for name in attributes:
        command += ["--output-attribute", name]
    done = subprocess.run(command, cwd=cwd, capture_output=True, text=True)
    if done.returncode != 0:
        sys.exit("schema_measure.py: uquery failed:\n" + done.stderr[-2000:])
    return json.loads(done.stdout)


def short(label):
    """`biz//lib/x:x` or `root//lib/x:x` -> `//lib/x:x` as written in the product's BUCK files."""
    return label[label.index("//"):] if not label.startswith("gate//") else label


def link_closure(links, module, tests, libraries):
    """The libraries the tests link besides MODULE, a library before the ones it depends on."""
    wanted, stack = set(), [d for t in tests for d in links[t]] + list(links[module])
    while stack:
        label = stack.pop()
        if label == module or label in wanted or label not in libraries:
            continue
        wanted.add(label)
        stack.extend(links[label])
    order = []

    def visit(label):
        if label in order:
            return
        for dep in sorted(links[label]):
            if dep in wanted:
                visit(dep)
        order.append(label)
    for label in sorted(wanted):
        visit(label)
    return list(reversed(order))


def cmd_package(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--buck", required=True)
    parser.add_argument("--cwd", required=True)
    parser.add_argument("--batch", type=int)
    parser.add_argument("--confirm")
    parser.add_argument("modules", nargs="+")
    args = parser.parse_args(argv)
    found = uquery(args.buck, args.cwd, "kind('^cxx_(library|test)$', //...)", ["buck.type", "deps", "exported_deps"])
    links, kinds = {}, {}
    for label, attrs in found.items():
        label = short(label)
        kinds[label] = attrs["buck.type"].split(":")[-1]
        links[label] = [short(d) for d in attrs.get("deps", []) + attrs.get("exported_deps", [])]
    libraries = {label for label, kind in kinds.items() if kind == "cxx_library"}
    calls = ['load("@gate//rules:c.bzl", "c_mutants")', 'load("@gate//rules:mutate_schema.bzl", "c_mutants_schema")', ""]
    extra = "".join(", %s = %r" % (k, v) for k, v in (("batch", args.batch), ("confirm", args.confirm)) if v is not None)
    for module in args.modules:
        if kinds.get(module) != "cxx_library":
            sys.exit("schema_measure.py: %s is not a library of the tree" % module)
        package = module[:module.index(":")]
        tests = sorted(t for t, kind in kinds.items() if kind == "cxx_test" and t.startswith(package + ":") and module in links[t])
        deps = [d for d in link_closure(links, module, tests, libraries) if d != "gate//ctest:ctest"]
        name = re.sub(r"[^a-z0-9_]", "_", module[2:].replace(":", "__"))
        common = 'module = "%s", tests = %s, deps = %s' % (module, json.dumps(tests), json.dumps(deps))
        calls.append('c_mutants(name = "%s_v1", %s)' % (name, common))
        calls.append('c_mutants_schema(name = "%s_schema", %s%s)' % (name, common, extra.replace("'", '"')))
    sys.stdout.write("\n".join(calls) + "\n")


def stage_of(category, identifier):
    if category == "mutant_run" and identifier.startswith("confirm/"):
        return "mutant_run(confirm)"
    if category == "mutant_run" and identifier.startswith("baseline/"):
        return "mutant_run(baseline)"
    return category


def stats(buck, cwd, log):
    text = subprocess.run([buck, "log", "show", log], cwd=cwd, capture_output=True, text=True, check=True).stdout
    total = {"actions": 0, "wall_s": 0.0, "exec_s": 0.0}
    by_target = {}
    for line in text.splitlines():
        if '"ActionExecution"' not in line or '"SpanEnd"' not in line:
            continue
        end = json.loads(line)["Event"]["data"]["SpanEnd"]
        act = end["data"]["ActionExecution"]
        owner = json.dumps(act["key"]["owner"])
        if "toolchains//" in owner and "biz//" not in owner or not act.get("commands"):
            continue
        ran = [c for c in act["commands"] if not c["details"]["command_kind"]["command"].get("RemoteCommand", {}).get("cache_hit")]
        if not ran or act.get("execution_kind") in (None, 0):
            continue
        found = re.search(r'"name": ?"([^"]+)"', owner)
        target = found.group(1) if found else "?"
        stage = stage_of(act["name"]["category"], act["name"].get("identifier", ""))
        wall = act.get("wall_time_us", 0) / 1e6
        exe = sum(c["details"]["metadata"].get("execution_time_us") or 0 for c in ran) / 1e6
        row = by_target.setdefault(target, {}).setdefault(stage, {"actions": 0, "wall_s": 0.0, "exec_s": 0.0})
        for r in (row, total):
            r["actions"] += 1
            r["wall_s"] += wall
            r["exec_s"] += exe
    return {"total": total, "by_target": by_target}


def cmd_stats(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--buck", required=True)
    parser.add_argument("--cwd", required=True)
    parser.add_argument("logs", nargs="+")
    args = parser.parse_args(argv)
    for log in args.logs:
        print(json.dumps({log: stats(args.buck, args.cwd, log)}, sort_keys=True))


def replay(tool_path, argv, cwd):
    """Run one `tool.py linkrun-batch ARGV` again in a child process with timers; returns the sums."""
    code = (
        "import importlib.util, json, os, sys, tempfile, time\n"
        "spec = importlib.util.spec_from_file_location('tool', sys.argv[1]); tool = importlib.util.module_from_spec(spec)\n"
        "spec.loader.exec_module(tool)\n"
        "t = {'links': 0, 'link_s': 0.0, 'runs': 0, 'run_s': 0.0, 'timeouts': 0, 'timeout_s': 0.0}\n"
        "inner_run, inner_link = tool.run_binary, tool.link_and_run\n"
        "def run_binary(binary, results, limit=tool.RUN_TIMEOUT_SECONDS):\n"
        "    start = time.monotonic(); rc, timed_out = inner_run(binary, results, limit); took = time.monotonic() - start\n"
        "    t['runs'] += 1; t['run_s'] += took; t['last'] = took\n"
        "    if timed_out: t['timeouts'] += 1; t['timeout_s'] += took\n"
        "    return rc, timed_out\n"
        "def link_and_run(command, out, limit=tool.RUN_TIMEOUT_SECONDS):\n"
        "    start = time.monotonic(); t['last'] = 0.0; wall = inner_link(command, out, limit)\n"
        "    t['links'] += 1; t['link_s'] += time.monotonic() - start - t['last']\n"
        "    return wall\n"
        "tool.run_binary, tool.link_and_run = run_binary, link_and_run\n"
        "argv, scratch = sys.argv[2:], tempfile.mkdtemp(prefix='v1-split-')\n"
        "i = 0\n"
        "while i < len(argv) and argv[i] != '--':\n"
        "    if argv[i] == '--item': argv[i + 2] = os.path.join(scratch, '%d.json' % i)\n"
        "    i += 1\n"
        "tool.cmd_linkrun_batch(argv)\n"
        "t.pop('last', None); print(json.dumps(t))\n")
    done = subprocess.run([sys.executable, "-I", "-B", "-c", code, tool_path] + argv, cwd=cwd, capture_output=True, text=True)
    if done.returncode != 0:
        sys.exit("schema_measure.py: a replayed command failed:\n" + done.stderr[-2000:])
    return json.loads(done.stdout.splitlines()[-1])


def cmd_v1_split(argv):
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("--buck", required=True)
    parser.add_argument("--cwd", required=True)
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--target", default="")
    parser.add_argument("--tool")
    parser.add_argument("log")
    args = parser.parse_args(argv)
    text = subprocess.run([args.buck, "log", "what-ran", "--format", "json", args.log], cwd=args.cwd, capture_output=True,
                          text=True, check=True).stdout
    jobs = []
    for line in text.splitlines():
        if not line.startswith("{"):
            continue
        entry = json.loads(line)
        command = entry.get("reproducer", {}).get("details", {}).get("command") or []
        identity = entry.get("identity", "")
        if "linkrun-batch" not in command or args.target not in identity or entry.get("reproducer", {}).get("executor") == "Cache":
            continue
        at = command.index("linkrun-batch")
        jobs.append((identity, args.tool or command[at - 1], command[at + 1:]))
    sums = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(args.jobs, 1)) as pool:
        for (identity, _, _), found in zip(jobs, pool.map(lambda job: replay(job[1], job[2], args.cwd), jobs)):
            target = identity.split(" ")[0]
            stage = "confirm" if " confirm/" in identity or "(mutant_run confirm/" in identity else "run"
            row = sums.setdefault(target, {}).setdefault(stage, {"actions": 0})
            row["actions"] += 1
            for key, value in found.items():
                row[key] = round(row.get(key, 0) + value, 3)
    print(json.dumps(sums, sort_keys=True))


COMMANDS = {"package": cmd_package, "stats": cmd_stats, "v1-split": cmd_v1_split}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in COMMANDS:
        sys.exit("usage: schema_measure.py {%s} ..." % "|".join(COMMANDS))
    COMMANDS[sys.argv[1]](sys.argv[2:])
