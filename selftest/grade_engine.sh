#!/usr/bin/env bash
# The graph engine of `rigor grade` (#364, part (a); docs/grade.md "Engines"), a step of selftest/grade.sh:
#   1. the selftest product's clean head graded by both engines gives the same `core` (core_sha256) and the same result
#      files, apart from what differs between any two grades (time, action counts, Buck2's stderr, the work dir);
#   2. the first graph grade, right after the in-process grade of a fresh nonce, executes no action of E1 (its event
#      logs, read with `buck2 log what-ran`): the evidence of every mode, the transitioned ones included, has the keys
#      the in-process builds gave it (docs/grade.md "Engines"); the same head graded again by the graph engine in a
#      fresh work dir runs no judge action (J1's event log) and no evidence action (every staged gate's
#      `executed_actions` is 0);
#   3. graded --uncached by the graph engine, every judge action runs and none is a cache hit, nor is any evidence
#      action of a staged gate;
#   4. a few canaries graded by both engines (tools/engine_compare.py) give the same result files and verdicts; the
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
  for t in "$work"/*/tree "$work"/*/tree-witness; do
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
  what_ran "$name" judges/j1.events.pb.zst j1
  for e1 in e1-1 e1-2; do what_ran "$name" "$e1.events.pb.zst" "$e1"; done
  (cd "$work/$name/tree" && bash gate/tools/buck2 kill >/dev/null 2>&1)
done

python3 -I - "$work" <<'EOF' || fail "the engines differ, or the graph engine reran or reused what it must not"
import json, os, sys
work = sys.argv[1]
VOLATILE = {"seconds", "executed_actions", "cached_actions", "stderr_tail"}
STAGED = ("build", "symbols", "semantic-suppressions", "structure", "mode-divergence", "tests-msan")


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


def evidence(name):
    """{action: executor} of E1's two builds in grade NAME (`buck2 log what-ran` of their event logs)."""
    found = {}
    for log in ("e1-1", "e1-2"):
        for line in open(os.path.join(work, "%s.%s.txt" % (name, log))):
            fields = line.rstrip("\n").split("\t")
            if len(fields) >= 4 and fields[0] == "build":
                found[fields[1]] = fields[2]
    return found


# The graph grade right after the in-process grade of this fresh nonce: E1 builds the evidence of every mode, the other
# modes through `rigor_evidence` transitions, and finds every action of it in the cache, so each has the key the
# in-process build (`--target-platforms`) gave it. A transition whose configuration differs is a new hash, new keys,
# and executed actions here.
after = evidence("graph")
ran = sorted(action for action, executor in after.items() if executor != "cache")
modes = {m for action in after for m in ("linux_san", "linux_msan", "linux_tsan") if "toolchains//:%s#" % m in action}
print("  E1 after the in-process grade: %d actions, %d executed; other modes built: %s" % (len(after), len(ran),
                                                                                       ", ".join(sorted(modes))))
assert after and not ran, ran[:5]
assert {"linux_san", "linux_msan"} <= modes, modes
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


def judges(name):
    lines = [line.split("\t") for line in open(os.path.join(work, name + ".j1.txt")) if "\trigor_judge" in line or
             "(rigor_judge " in line]
    return [fields[2] for fields in lines]


staged = [g for g in ("contract", "suppressions", "buckfiles", "semantic-suppressions", "symbols", "layering", "decoupling",
                      "build", "structure", "mode-divergence", "applicability", "tests-release", "tests-san", "tests-msan",
                      "tests-tsan", "tests-stub")]
first, repeat, uncached = judges("graph"), judges("graph-repeat"), judges("graph-uncached")
print("  judge actions: first graph grade %d (%d executed), repeat %d (%d executed), uncached %d (%d cache hits)" % (
    len(first), sum(e != "cache" for e in first), len(repeat), sum(e != "cache" for e in repeat), len(uncached),
    sum(e == "cache" for e in uncached)))
assert len(repeat) == len(staged) and all(e == "cache" for e in repeat), repeat
assert len(uncached) == len(staged) and all(e != "cache" for e in uncached), uncached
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
print("  repeat: no staged gate executed an evidence action; uncached: none found one in the cache")
EOF

echo "  canaries under both engines (tools/engine_compare.py)"
python3 -I -B tools/engine_compare.py --jobs 6 --only control --only builtin-alloca --only unicode-directive-mode-header \
    --only structure-recursion --only mode-divergent --only failing-test --only threads-undeclared \
    --only android-so-denied-symbol --only system-lib-not-allowed --only stub-green --only decoupling-interface-changed \
    --only layering-undeclared-edge --only level-key-l2 --only odd-file-names > "$work/canaries.log" 2>&1 \
  || { tail -n 40 "$work/canaries.log" >&2; fail "the canaries differ between the engines"; }
tail -n 8 "$work/canaries.log"
echo "selftest/grade_engine.sh: passed"
