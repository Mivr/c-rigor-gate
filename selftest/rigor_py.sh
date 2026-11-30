#!/usr/bin/env bash
# Self-test of the module graph of gate//gate/rigor_lib on RE (#360, docs/rigor-py.md). Run by selftest/product_checks.sh.
# Needs bash, python3 (stdlib), tools/buck2.
set -uo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"
B=(tools/buck2)
lib="//gate/rigor_lib"
scratch="selftest/scratch_py"
copy="//$scratch/rigor_lib"
out="$(mktemp -d)"
cleanup() { rm -rf "$scratch" "$out"; }
trap cleanup EXIT

step=0
fail() { echo "FAIL [$step]: $1" >&2; [ -n "${2:-}" ] && { echo "---- output ----" >&2; tail -n 40 "$2" >&2; }; exit 1; }
begin() { step=$((step + 1)); echo "[$step] $1"; CUR="$1"; }
strip_ansi() { sed 's/\x1b\[[0-9;]*m//g'; }
run() { local log="$1"; shift; "${B[@]}" "$@" 2>&1 | strip_ansi > "$log"; return "${PIPESTATUS[0]}"; }
must_pass() { local log="$out/$step.log"; run "$log" "$@" || fail "$CUR: buck2 $* failed" "$log"; }
labels() { local name; for name in $closures; do printf '%s:%s ' "$1" "$name"; done; }
ran() { "${B[@]}" log what-ran --filter-category rigor_py_imports --format json 2> "$out/ran.err" > "$1" || fail "$CUR: what-ran" "$out/ran.err"; }

closures="$(python3 -I tools/pydeps.py --closures)" || fail "tools/pydeps.py --closures"
[ -n "$closures" ] || fail "no rigor_py_closure in $lib"

begin "every closure of $lib imports its main on RE from the closure alone"
must_pass build $(labels "$lib") --show-full-output
python3 -I - "$out/$step.log" $closures <<'PY' || fail "$CUR" "$out/$step.log"
import sys
log, names = sys.argv[1], sys.argv[2:]
outputs = {}
for line in open(log):
    parts = line.split()
    if len(parts) == 2 and ":" in parts[0]:
        outputs[parts[0].rsplit(":", 1)[1]] = parts[1]
versions = set()
for name in names:
    lines = open(outputs[name]).read().splitlines()
    assert len(lines) > 1, (name, lines)
    versions.add(lines[0])
print("  %d closures imported; worker python: %s" % (len(names), " | ".join(sorted(versions))))
PY

begin "aquery: each closure's input set is the pydeps closure of its main, and only judge_layering holds layering_check.py"
for name in $closures; do
  "${B[@]}" aquery "all_actions($lib:$name)" --output-all-attributes > "$out/aq_$name.json" 2> "$out/aq.err" \
    || fail "$CUR: aquery $name" "$out/aq.err"
  python3 -I tools/pydeps.py --closure "$name" > "$out/pd_$name.txt" || fail "$CUR: pydeps --closure $name"
done
python3 -I - "$out" $closures <<'PY' || fail "$CUR"
import json, sys
out, names = sys.argv[1], sys.argv[2:]
holders = []
for name in names:
    actions = list(json.load(open("%s/aq_%s.json" % (out, name))).values())
    manifests = [a for a in actions if a.get("category") == "write_json" and a.get("identifier") == "closure.json"]
    runs = [a for a in actions if a.get("category") == "rigor_py_imports"]
    assert len(manifests) == 1 and len(runs) == 1, (name, actions)
    files = json.loads(manifests[0]["contents"])
    expected = open("%s/pd_%s.txt" % (out, name)).read().split()
    assert files == expected, (name, sorted(set(files) - set(expected)), sorted(set(expected) - set(files)))
    cmd = runs[0]["cmd"]
    assert "/usr/bin/env, python3, -I, -S, -B, -c, " in cmd, (name, cmd[:80])
    assert "/__%s__/closure/gate, " % name in cmd, (name, cmd)
    executor = runs[0].get("buck.executor_configuration", "remote")
    assert "remote" in executor.lower() and not executor.startswith("Local"), (name, executor)
    if "gate/rigor_lib/layering_check.py" in files:
        holders.append(name)
assert holders == ["judge_layering"], holders
print("  %d closures: rule input set == pydeps closure; layering_check.py only in %s" % (len(names), holders))
PY

begin "RE: in a copy of the library, a change to layering_check.py re-runs only judge_layering, with a new digest"
rm -rf "$scratch"
mkdir -p "$scratch/rigor_lib"
cp gate/rigor_lib/BUCK gate/rigor_lib/*.py "$scratch/rigor_lib/"
nonce="$(date +%s%N)-$$"
printf '\nSELFTEST_NONCE = "%s"\n' "$nonce" >> "$scratch/rigor_lib/__init__.py"
must_pass build $(labels "$copy")
ran "$out/ran1.jsonl"
printf '\nSELFTEST_NONCE = "%s"\n' "$nonce" >> "$scratch/rigor_lib/layering_check.py"
must_pass build $(labels "$copy")
ran "$out/ran2.jsonl"
python3 -I - "$out/ran1.jsonl" "$out/ran2.jsonl" $closures <<'PY' || fail "$CUR"
import json, re, sys
def closure_of(identity):
    found = re.search(r"rigor_py_imports (\S+?)\)", identity) or re.match(r"\S*:(\S+)", identity)
    return found.group(1)
def executed(path):
    found = {}
    for line in open(path):
        if line.strip():
            item = json.loads(line)
            executor = item["reproducer"]["executor"]
            assert not executor.lower().startswith(("local", "worker")), item
            if executor.lower().startswith("re"):
                found[closure_of(item["identity"])] = item["reproducer"]["details"]["digest"]
    return found
first, second = executed(sys.argv[1]), executed(sys.argv[2])
names = sys.argv[3:]
assert sorted(first) == sorted(names), (sorted(first), names)
assert sorted(second) == ["judge_layering"], second
assert second["judge_layering"] != first["judge_layering"], (first["judge_layering"], second["judge_layering"])
print("  first build: all %d import actions ran on RE; after the change only judge_layering ran: %s -> %s" % (
    len(first), first["judge_layering"], second["judge_layering"]))
PY

begin "RE: with :layering_os removed from layering_check's deps in BUCK, judge_layering fails with ImportError"
python3 -I - "$scratch/rigor_lib/BUCK" <<'PY' || fail "$CUR: could not remove the dep"
import re, sys
path = sys.argv[1]
text = open(path).read()
start = text.index('name = "layering_check"')
end = text.index("\n)", start)
call = re.sub(r'\s*":layering_os",?', "", text[start:end], count=1)
assert call != text[start:end]
open(path, "w").write(text[:start] + call + text[end:])
PY
if run "$out/removed.log" build "$copy:judge_layering"; then fail "$CUR: the closure without layering_os built" "$out/removed.log"; fi
grep -q "ImportError: .*layering_os" "$out/removed.log" || fail "$CUR: failed for another reason" "$out/removed.log"
grep -q "Action failed: .*(rigor_py_imports judge_layering)" "$out/removed.log" || fail "$CUR: not the import action" "$out/removed.log"
grep -q "Remote command returned non-zero exit code" "$out/removed.log" || fail "$CUR: not run on RE" "$out/removed.log"
grep -E "Action failed|command returned non-zero|ImportError: .*layering_os" "$out/removed.log" | sed 's/^/  /'

echo "elapsed ${SECONDS}s"
echo "ALL CHECKS PASSED ($step)"
