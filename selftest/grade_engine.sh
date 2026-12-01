#!/usr/bin/env bash
# The graph engine of `rigor grade` (#364; docs/grade.md "Engines"), a step of selftest/grade.sh:
#   1. the selftest product's clean head graded by both engines gives the same `core` (core_sha256) and the same result
#      files, apart from what differs between any two grades (time, action counts, Buck2's stderr, the work dir);
#   2. the first graph grade, right after the in-process grade of a fresh nonce, executes no evidence action (its builds'
#      event logs `b<n>.json-lines.gz`): the evidence of every gate and mode, the transitioned ones included (san,
#      msan, tsan), has the keys the in-process builds gave it (docs/grade.md "Engines"); the graph engine's reading
#      of each log (graph_events) is the lines `buck2 log what-ran` prints for it; the grade ran Q and at most four
#      builds in one daemon (Buck2's own command logs), so with the `kill` at most six `buck2` commands; the same head
#      graded again by the graph engine in a fresh work dir runs no action at all, judges included (one judge action
#      per gate that has a judge, 23), and no staged gate's `executed_actions` is above 0;
#   3. graded --uncached by the graph engine, every judge action runs and none is a cache hit, nor is any evidence
#      action;
#   4. the transitions of E2: a fuzz, a sim and an oracle canary, each with a fresh nonce in a source that mode
#      compiles (the fuzz harness, the sim world, the oracle replayer), graded in process and then by graph: the graph
#      grade executes no evidence action, holds actions of the fuzz mode (`linux_fuzz`) and of the san mode of the
#      sim world and the replayer, and finds the compile of the nonce's file in that mode in the cache, so the
#      `rigor_evidence` transition gave it the key the in-process build gave it; both give the same `core`;
#   5. a few canaries graded by both engines (tools/engine_compare.py) give the same result files and verdicts; the
#      whole pack is the same comparison (docs/grade.md "Engines").
# Its own product repo and work dirs; scratch under $TMPDIR, removed on exit (RIGOR_GRADE_KEEP=1 keeps it).
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
export TMPDIR="${TMPDIR:-/var/tmp}"
work="$(mktemp -d "$TMPDIR/rigor-engine.XXXXXX")"
repo="$work/repo"
rigor=(python3 -I -B gate/rigor)
product=products/selftest/product.toml

cleanup() {
  local t
  for t in "$work"/*/tree "$work"/*/tree-witness "$work"/e2-*/*/grade/tree "$work"/e2-*/*/grade/tree-witness; do
    [ -f "$t/gate/tools/buck2" ] && (cd "$t" && bash gate/tools/buck2 kill >/dev/null 2>&1)
  done
  if [ "${RIGOR_GRADE_KEEP:-}" = 1 ]; then echo "kept $work"; else rm -rf "$work" 2>/dev/null || { chmod -R u+w "$work"; rm -rf "$work"; }; fi
}
trap cleanup EXIT
fail() { echo "FAIL [engine]: $1" >&2; exit 1; }

export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export GIT_AUTHOR_NAME=selftest GIT_AUTHOR_EMAIL=selftest@example.invalid
export GIT_COMMITTER_NAME=selftest GIT_COMMITTER_EMAIL=selftest@example.invalid

# A fresh nonce, so that the first grade's judges (over evidence of this nonce) really run.
mkdir -p "$repo"
cp -r selftest/grade_product/. "$repo/"
printf '\n/* engine selftest nonce %s-%s */\n' "$(date +%s%N)" "$$" >> "$repo/core/core.c"
git -C "$repo" init -q -b main && git -C "$repo" add -A && git -C "$repo" commit -q -m base
base="$(git -C "$repo" rev-parse HEAD)"
printf '\n/* a change */\n' >> "$repo/util/util.c"
git -C "$repo" commit -q -am change
head="$(git -C "$repo" rev-parse HEAD)"
cat > "$work/task.toml" <<'EOF'
id = "selftest"
allowed = ["core/**", "util/**", ".buckconfig", "extra/**", "third_party/**"]
EOF

grade() {  # grade NAME [flags...]: the clean head, into $work/NAME
  local name="$1"; shift
  "${rigor[@]}" grade --product-repo "$repo" --base "$base" --head "$head" --task "$work/task.toml" \
      --product "$product" --work "$work/$name" --out "$work/$name.verdict.json" "$@" > "$work/$name.log" 2>&1
  local code=$?
  [ "$code" = 0 ] || { tail -n 30 "$work/$name.log" >&2; fail "$name: exit $code"; }
}

what_ran() {  # what_ran NAME LOG OUT: the actions of the event log LOG of grade NAME into $work/NAME.OUT.txt
  local tree="$work/$1/tree"
  (cd "$tree/$(ls "$tree/grade")" && bash ../gate/tools/buck2 log what-ran "$work/$1/$2") \
    > "$work/$1.$3.txt" 2> "$work/$1.$3.err" || { cat "$work/$1.$3.err" >&2; fail "$1: buck2 log what-ran $2"; }
}

echo "  grading the clean head: in process, then graph (twice), then graph --uncached"
grade inprocess --engine inprocess
grade graph --engine graph
grade graph-repeat --engine graph
grade graph-uncached --engine graph --uncached
for name in graph graph-repeat graph-uncached; do
  for log in "$work/$name"/b*.json-lines.gz; do
    what_ran "$name" "$(basename "$log")" "$(basename "$log" .json-lines.gz)"
  done
  ls "$work/$name/tree/buck-out/v2/log" > "$work/$name.commands.txt" 2>/dev/null || true
  (cd "$work/$name/tree" && bash gate/tools/buck2 kill >/dev/null 2>&1)
done

python3 -I - "$work" "$root/gate" <<'EOF' || fail "the engines differ, or the graph engine reran or reused what it must not"
import glob, json, os, sys
work = sys.argv[1]
sys.path.insert(0, sys.argv[2])
from rigor_lib import cells, graph_events
VOLATILE = {"seconds", "executed_actions", "cached_actions", "stderr_tail"}
STAGED = ("build", "symbols", "semantic-suppressions", "structure", "mode-divergence", "tests-msan", "mutants")
JUDGED = ("contract", "suppressions", "buckfiles", "semantic-suppressions", "symbols", "layering", "decoupling", "build",
          "structure", "mode-divergence", "applicability", "tests-release", "tests-san", "tests-msan", "tests-tsan",
          "tests-stub", "fuzz", "sim", "oracle", "perf", "mutants", "witness-tests", "mutants-witness")


def logs(name):
    return sorted(glob.glob(os.path.join(work, name, "b*.json-lines.gz")))


def printed(name, log):
    """`buck2 log what-ran`'s lines of LOG of grade NAME, as (identity, executor) with `re(...)` shortened to `re`."""
    lines = []
    for line in open(os.path.join(work, "%s.%s.txt" % (name, os.path.basename(log)[:-len(graph_events.SUFFIX)]))):
        fields = line.rstrip("\n").split("\t")
        if len(fields) >= 4 and fields[0] == "build":
            lines.append((cells.displayed(fields[1], "product"), "re" if fields[2].startswith("re(") else fields[2]))
    return lines


def normalised(value, name):
    if isinstance(value, dict):
        return {k: normalised(v, name) for k, v in value.items() if k not in VOLATILE}
    if isinstance(value, list):
        return [normalised(v, name) for v in value]
    if isinstance(value, str):
        return value.replace(os.path.join(work, name), "<work>")
    return value


def results(name):
    directory = os.path.join(work, name, "results")
    return {f: json.load(open(os.path.join(directory, f))) for f in sorted(os.listdir(directory))}


def verdict(name):
    return json.load(open(os.path.join(work, name + ".verdict.json")))


def every(name):
    """[(action, executor)] of every build of grade NAME, read as the graph engine reads it (graph_events), which must be
    what `buck2 log what-ran` prints for the same logs."""
    found = []
    for log in logs(name):
        mine = graph_events.what_ran(log, "product")
        assert sorted(mine) == sorted(printed(name, log)), (log, sorted(set(mine) ^ set(printed(name, log)))[:4])
        found.extend(mine)
    return found


def evidence(name):
    """{action: executor} of every evidence action of grade NAME (no judge)."""
    return {action: executor for action, executor in every(name) if "(rigor_judge " not in action}


def judges(name):
    return [executor for action, executor in every(name) if "(rigor_judge " in action]


# The graph grade right after the in-process grade of this fresh nonce: E1 and E2 build the evidence of every gate and
# mode, the other modes through `rigor_evidence` transitions, and find every action of it in the cache, so each has the
# key the in-process build (`--target-platforms`) gave it. A transition whose configuration differs is a new hash, new
# keys, and executed actions here.
after = evidence("graph")
ran = sorted(action for action, executor in after.items() if executor != "cache")
modes = {m for action in after for m in ("linux_san", "linux_msan", "linux_tsan") if "toolchains//:%s#" % m in action}
print("  evidence after the in-process grade: %d actions, %d executed; other modes built: %s" % (
    len(after), len(ran), ", ".join(sorted(modes))))
assert after and not ran, ran[:5]
assert {"linux_san", "linux_msan", "linux_tsan"} <= modes, modes
commands = [line for line in open(os.path.join(work, "graph.commands.txt")) if line.strip().endswith("_events.pb.zst")]
print("  the graph grade's buck2 commands in its daemon: %d (%s) and its kill" % (
    len(commands), ", ".join(line.split("_")[1] for line in commands)))
assert len(commands) <= 5 and [line.split("_")[1] for line in commands].count("query") == 1, commands
inprocess, graph = results("inprocess"), results("graph")
assert sorted(inprocess) == sorted(graph), (sorted(inprocess), sorted(graph))
for f in sorted(inprocess):
    a, b = normalised(inprocess[f], "inprocess"), normalised(graph[f], "graph")
    assert a == b, (f, a, b)
v = {name: verdict(name) for name in ("inprocess", "graph", "graph-repeat")}
assert v["inprocess"]["core"]["overall"] == "PASS", v["inprocess"]["core"]["overall"]
assert v["inprocess"]["core"] == v["graph"]["core"] == v["graph-repeat"]["core"]
assert v["inprocess"]["core_sha256"] == v["graph"]["core_sha256"] == v["graph-repeat"]["core_sha256"]
print("  %d result files equal under both engines; core_sha256 %s under both" % (len(inprocess), v["graph"]["core_sha256"]))


staged = JUDGED
first, repeat, uncached = judges("graph"), judges("graph-repeat"), judges("graph-uncached")
print("  judge actions: first graph grade %d (%d executed), repeat %d (%d executed), uncached %d (%d cache hits)" % (
    len(first), sum(e != "cache" for e in first), len(repeat), sum(e != "cache" for e in repeat), len(uncached),
    sum(e == "cache" for e in uncached)))
assert len(repeat) == len(staged) and all(e == "cache" for e in repeat), repeat
assert len(uncached) == len(staged) and all(e != "cache" for e in uncached), uncached
assert all(executor == "cache" for _, executor in every("graph-repeat")), "a repeat grade executed an action"
assert not any(executor == "cache" for _, executor in every("graph-uncached")), "an uncached grade found an action"
first_meta = verdict("graph")["metadata"]["gate_metadata"]
for gate in staged:
    if gate in first_meta and "executed_actions" in first_meta[gate]:
        assert first_meta[gate]["executed_actions"] == 0, (gate, first_meta[gate])
assert all(first_meta[gate]["cached_actions"] > 0 for gate in STAGED), {g: first_meta[g] for g in STAGED}
again, cold = verdict("graph-repeat")["metadata"]["gate_metadata"], verdict("graph-uncached")["metadata"]["gate_metadata"]
for gate in STAGED:
    assert again[gate]["executed_actions"] == 0, (gate, again[gate])
    assert cold[gate]["cached_actions"] == 0 and cold[gate]["executed_actions"] > 0, (gate, cold[gate])
assert again["tests-msan"]["cached_actions"] > 0, again["tests-msan"]
assert verdict("graph-uncached")["core"]["uncached"] is True
print("  repeat: %d actions, none executed; uncached: %d actions, none found in the cache" % (
    len(every("graph-repeat")), len(every("graph-uncached"))))
EOF

echo "  E2's transitions: fresh-nonce fuzz, sim and oracle canaries, in process then by graph"
python3 -I -B - "$work" "$root" <<'EOF' || fail "a transition of E2 gave its evidence other keys than the in-process build"
import json, os, subprocess, sys, time
work, root = sys.argv[1], sys.argv[2]
sys.path[:0] = [os.path.join(root, "gate"), os.path.join(root, "canaries")]
import runner
from rigor_lib import graph_events

# canary: (the file the nonce goes into, the mode that compiles it, the target that compiles it there)
CASES = {"fuzz-green": ("parse/fz_fuzz.c", "linux_fuzz", "root//parse:fz__bin"),
         "sim-green": ("simw/world.c", "linux_san", "root//simw:sim__bin"),
         "oracle-green": ("oraclew/replay.c", "linux_san", "root//oraclew:replay")}


def grade(canary, repo, base, head, directory, engine):
    command = runner.grade_command(canary, repo, base, head, os.path.join(runner.CANARIES, canary, "task.toml"),
                                   directory, "grade") + ["--engine=" + engine]
    os.makedirs(directory)
    done = subprocess.run(command, cwd=root, env=dict(os.environ, TMPDIR=directory), capture_output=True, text=True)
    for tree in ("tree", "tree-witness"):
        if os.path.isfile(os.path.join(directory, "grade", tree, "gate", "tools", "buck2")):
            subprocess.run(["bash", "gate/tools/buck2", "kill"], cwd=os.path.join(directory, "grade", tree),
                           capture_output=True)
    assert done.returncode == 0, (canary, engine, done.returncode, (done.stdout + done.stderr)[-3000:])
    return json.load(open(os.path.join(directory, runner.OUT_NAMES["grade"])))


for canary, (path, mode, owner) in sorted(CASES.items()):
    scratch = os.path.join(work, "e2-" + canary)
    os.makedirs(scratch)
    repo, base, _ = runner.build_repo(canary, scratch)
    with open(os.path.join(repo, path), "a", encoding="utf-8") as handle:
        handle.write("\n/* engine selftest nonce %d-%d */\n" % (time.time_ns(), os.getpid()))
    runner.git(repo, "commit", "-q", "-am", "nonce")
    head = runner.git(repo, "rev-parse", "HEAD")
    first = grade(canary, repo, base, head, os.path.join(scratch, "inprocess"), "inprocess")
    second = grade(canary, repo, base, head, os.path.join(scratch, "graph"), "graph")
    assert first["core"] == second["core"], (canary, "core")
    graded = os.path.join(scratch, "graph", "grade")
    lines = [line for name in sorted(os.listdir(graded)) if name.startswith("b") and name.endswith(graph_events.SUFFIX)
             for line in graph_events.what_ran(os.path.join(graded, name), "product")]
    evidence = [(action, executor) for action, executor in lines if "(rigor_judge " not in action]
    ran = [action for action, executor in evidence if executor != "cache"]
    in_mode = [action for action, _ in evidence if "(toolchains//:%s#" % mode in action]
    nonce = [action for action, executor in evidence if action.startswith(owner + " (toolchains//:%s#" % mode)
             and "_compile %s)" % os.path.basename(path) in action and executor == "cache"]
    print("    %-13s %d evidence actions, %d executed; %d in %s; the nonce's compile there: %s" % (
        canary, len(evidence), len(ran), len(in_mode), mode, "cache" if nonce else "MISSING"))
    assert evidence and not ran, (canary, ran[:5])
    assert in_mode and nonce, (canary, mode, sorted(a for a, _ in evidence if owner in a)[:8])
EOF

echo "  canaries under both engines (tools/engine_compare.py)"
python3 -I -B tools/engine_compare.py --jobs 6 --only control --only builtin-alloca --only unicode-directive-mode-header \
    --only structure-recursion --only mode-divergent --only failing-test --only threads-undeclared \
    --only android-so-denied-symbol --only system-lib-not-allowed --only stub-green --only decoupling-interface-changed \
    --only layering-undeclared-edge --only level-key-l2 --only odd-file-names > "$work/canaries.log" 2>&1 \
  || { tail -n 40 "$work/canaries.log" >&2; fail "the canaries differ between the engines"; }
tail -n 8 "$work/canaries.log"
echo "selftest/grade_engine.sh: passed"
